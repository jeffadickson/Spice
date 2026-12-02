//! Independent resistor noise powers transferred through the selected AC solver.
//! PSDs are internal A²/Hz or V²/Hz; the public default exports ASD and RMS.
use crate::{
    circuit::{Circuit, Element},
    compile::CompiledCircuit,
    error::{ErrorCode, SimError, SimResult},
    ids::NodeId,
    linalg::LinearSolver,
};
use num_complex::Complex64;
use serde::{Deserialize, Serialize};
use std::collections::HashSet;
/// Complete native resistor provenance. R/M is the compiled DC resistance;
/// lengths/edge reductions are SI metres and temperature is kelvin.
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct ResistorNoiseSpec {
    pub id: String,
    /// Independent parallel-copy factor, not a coherent amplitude multiplier.
    pub multiplicity: f64,
    pub temperature_kelvin: f64,
    /// Temperature/scale-corrected resistance before the multiplicity division.
    pub per_copy_ohms: f64,
    pub length_m: f64,
    pub width_m: f64,
    /// Native SHORT/DLR edge reduction; effective length subtracts twice this.
    pub short_m: f64,
    /// Native NARROW/DW edge reduction; effective width subtracts twice this.
    pub narrow_m: f64,
    pub length_exponent: f64,
    pub width_exponent: f64,
    pub flicker_coefficient: f64,
    pub current_exponent: f64,
    pub frequency_exponent: f64,
}
/// One-sided amplitude spectral densities at one exact requested frequency.
#[derive(Debug, Clone, Serialize)]
pub struct NoiseSample {
    pub frequency_hz: f64,
    pub output_density: f64,
    pub input_density: f64,
}
/// Two logical plots from one physical analysis: spectrum and integrated RMS.
#[derive(Debug, Clone, Serialize)]
pub struct NoiseResult {
    pub samples: Vec<NoiseSample>,
    pub output_total: f64,
    pub input_total: f64,
    /// Base RMS unit; each output_density sample has this unit/sqrt(Hz).
    pub output_unit: &'static str,
    /// Base RMS unit; each input_density sample has this unit/sqrt(Hz).
    pub input_unit: &'static str,
    pub representation: &'static str,
    pub bias: Vec<f64>,
    /// Logical complex RHS solves; bounded factor-internal refinement is separate.
    pub complex_solves: usize,
}
/// Pinned ngspice47+ constant, deliberately retained for this compatibility law.
const BOLTZMANN: f64 = 1.38064852e-23;
/// Validate the entire explicit inventory before OP, model loading or solver work.
pub fn validate(
    circuit: &Circuit,
    frequencies: &[f64],
    p: NodeId,
    n: NodeId,
    input: &str,
    specs: &[ResistorNoiseSpec],
) -> SimResult<()> {
    if frequencies.len() < 2
        || frequencies.len() > 10_000
        || frequencies
            .iter()
            .any(|f| !f.is_finite() || *f <= 0. || !(std::f64::consts::TAU * f).is_finite())
        || frequencies.windows(2).any(|p| p[0] >= p[1])
    {
        return Err(SimError::invalid(
            "noise requires 2..10000 strictly increasing positive frequencies",
        ));
    }
    if frequencies
        .len()
        .checked_mul(specs.len() + 1)
        .is_none_or(|work| work > 100_000)
    {
        return Err(SimError::new(
            ErrorCode::ResourceExhausted,
            "noise complex-solve budget exceeded",
        ));
    }
    if p.0 >= circuit.nodes.len() || n.0 >= circuit.nodes.len() || p == n {
        return Err(SimError::invalid("invalid differential noise output"));
    }
    if circuit.elements.iter().any(|e| {
        !matches!(
            e,
            Element::Resistor { .. } | Element::Voltage { .. } | Element::Current { .. }
        )
    }) {
        return Err(SimError::new(
            ErrorCode::Unsupported,
            "noise requires declared resistor models and ideal independent sources; other model noise is unqualified",
        ));
    }
    if !circuit
        .elements
        .iter()
        .any(|e| matches!(e,Element::Voltage{id,..}|Element::Current{id,..} if id==input))
    {
        return Err(SimError::invalid(
            "noise input must identify one independent source",
        ));
    }
    let resistors: Vec<_> = circuit
        .elements
        .iter()
        .filter_map(|e| {
            if let Element::Resistor { id, ohms, .. } = e {
                Some((id, *ohms))
            } else {
                None
            }
        })
        .collect();
    if specs.is_empty() || specs.len() != resistors.len() {
        return Err(SimError::invalid("incomplete resistor noise inventory"));
    }
    let mut ids = HashSet::new();
    for spec in specs {
        if !ids.insert(&spec.id) {
            return Err(SimError::invalid("duplicate resistor noise descriptor"));
        }
        let Some((_, ohms)) = resistors.iter().find(|(id, _)| **id == spec.id) else {
            return Err(SimError::invalid("foreign resistor noise descriptor"));
        };
        let fields = [
            spec.multiplicity,
            spec.temperature_kelvin,
            spec.per_copy_ohms,
            spec.length_m,
            spec.width_m,
            spec.short_m,
            spec.narrow_m,
            spec.length_exponent,
            spec.width_exponent,
            spec.flicker_coefficient,
            spec.current_exponent,
            spec.frequency_exponent,
        ];
        let length = spec.length_m - 2. * spec.short_m;
        let width = spec.width_m - 2. * spec.narrow_m;
        if fields.iter().any(|v| !v.is_finite())
            || spec.multiplicity <= 0.
            || spec.temperature_kelvin <= 0.
            || spec.per_copy_ohms <= 0.
            || !ohms.is_finite()
            || *ohms <= 0.
            || spec.length_m <= 0.
            || spec.width_m <= 0.
            || !length.is_finite()
            || length <= 0.
            || !width.is_finite()
            || width <= 0.
            || spec.length_exponent < 0.
            || spec.width_exponent < 0.
            || spec.flicker_coefficient < 0.
            || spec.current_exponent < 0.
        {
            return Err(SimError::invalid(
                "invalid resistor noise temperature, geometry or coefficient",
            ));
        }
        let effective = spec.per_copy_ohms / spec.multiplicity;
        if !effective.is_finite()
            || effective <= 0.
            || (effective - *ohms).abs() > 8. * f64::EPSILON * effective.abs().max(ohms.abs())
        {
            return Err(SimError::invalid(
                "noise multiplicity/resistance provenance mismatch",
            ));
        }
    }
    Ok(())
}
fn voltage(x: &[f64], node: NodeId) -> f64 {
    node.unknown().map_or(0., |i| x[i])
}
fn finite_power(log: f64) -> SimResult<f64> {
    let v = log.exp();
    if !log.is_finite() || !v.is_finite() || v <= 0. {
        Err(SimError::new(
            ErrorCode::NumericalFailure,
            "noise power outside finite representable range",
        ))
    } else {
        Ok(v)
    }
}
fn log_magnitude(value: Complex64) -> Option<f64> {
    let scale = value.re.abs().max(value.im.abs());
    (scale > 0. && scale.is_finite())
        .then(|| scale.ln() + (value.re / scale).hypot(value.im / scale).ln())
}
fn transfer_power(source: f64, transfer: Complex64) -> SimResult<f64> {
    if source == 0. {
        return Ok(0.);
    }
    match log_magnitude(transfer) {
        None if transfer == Complex64::new(0., 0.) => Ok(0.),
        Some(log) => finite_power(source.ln() + 2. * log),
        _ => Err(SimError::new(
            ErrorCode::NumericalFailure,
            "nonfinite noise transfer",
        )),
    }
}
/// Integrate one component's native log-log interpolation. White and 1/f
/// limits are explicit. The log floor/thresholds match pinned ninteg/noisedef;
/// std exp_m1 avoids cancellation, and unrepresentable arithmetic refuses.
fn integrate_component(old: f64, new: f64, f0: f64, f1: f64) -> SimResult<f64> {
    if old == 0. && new == 0. {
        return Ok(0.);
    }
    let l0 = old.max(1e-38).ln();
    let l1 = new.max(1e-38).ln();
    let dl = f1.ln() - f0.ln();
    if !dl.is_finite() || dl <= 0. {
        return Err(SimError::invalid(
            "noise logarithmic interval cannot advance",
        ));
    }
    let exponent = (l1 - l0) / dl;
    let result = if exponent.abs() < 1e-10 {
        new * (f1 - f0)
    } else if (exponent + 1.).abs() < 1e-10 {
        (l1 - exponent * f1.ln()).exp() * dl
    } else {
        let power = exponent + 1.;
        let factor = -(-power * dl).exp_m1() / power;
        finite_power(l1 + f1.ln() + factor.ln())?
    };
    if !result.is_finite() || result < 0. {
        return Err(SimError::new(
            ErrorCode::NumericalFailure,
            "nonfinite integrated noise power",
        ));
    }
    Ok(result)
}
/// Executes one same-bias resistor-noise operation. Other independent AC
/// sources are zero; each independent resistor's powers are summed, not amplitudes.
pub fn run(
    plan: &CompiledCircuit,
    frequencies: &[f64],
    output_p: NodeId,
    output_n: NodeId,
    input: &str,
    specs: &[ResistorNoiseSpec],
    solver: &dyn LinearSolver,
) -> SimResult<NoiseResult> {
    validate(
        plan.circuit(),
        frequencies,
        output_p,
        output_n,
        input,
        specs,
    )?;
    let bias = crate::dc::operating_point(plan, solver)?;
    let (g, c) = crate::newton::bias_matrices_csc(plan, &bias)?;
    let input_element = plan
        .circuit()
        .elements
        .iter()
        .find(|e| e.id() == input)
        .ok_or_else(|| SimError::invalid("missing noise input"))?;
    let input_unit = if matches!(input_element, Element::Voltage { .. }) {
        "V"
    } else {
        "A"
    };
    let mut excitation = vec![Complex64::new(0., 0.); plan.unknown_count()];
    match input_element {
        Element::Voltage { id, .. } => {
            excitation[plan
                .branch_index(id)
                .ok_or_else(|| SimError::invalid("missing noise source branch"))?] =
                Complex64::new(1., 0.)
        }
        Element::Current { p, n, .. } => {
            if let Some(i) = p.unknown() {
                excitation[i].re -= 1.;
            }
            if let Some(i) = n.unknown() {
                excitation[i].re += 1.;
            }
        }
        _ => unreachable!(),
    }
    let mut sources = Vec::new();
    for spec in specs {
        let element = plan
            .circuit()
            .elements
            .iter()
            .find(|e| e.id() == spec.id)
            .ok_or_else(|| SimError::invalid("missing noisy resistor"))?;
        let Element::Resistor { p, n, ohms, .. } = element else {
            unreachable!()
        };
        let current = (voltage(&bias, *p) - voltage(&bias, *n)) / ohms;
        if !current.is_finite() {
            return Err(SimError::new(
                ErrorCode::NumericalFailure,
                "nonfinite noise bias current",
            ));
        }
        let white = finite_power((4. * BOLTZMANN).ln() + spec.temperature_kelvin.ln() - ohms.ln())?;
        let flicker_log =
            if spec.flicker_coefficient == 0. || current == 0. && spec.current_exponent > 0. {
                None
            } else {
                let log_current = if spec.current_exponent == 0. {
                    0.
                } else {
                    spec.current_exponent * (current.abs().ln() - spec.multiplicity.ln())
                };
                Some(
                    spec.multiplicity.ln() + spec.flicker_coefficient.ln() + log_current
                        - spec.length_exponent * (spec.length_m - 2. * spec.short_m).ln()
                        - spec.width_exponent * (spec.width_m - 2. * spec.narrow_m).ln(),
                )
            };
        sources.push((*p, *n, white, flicker_log, spec.frequency_exponent));
    }
    let mut samples = Vec::new();
    let mut previous: Option<(f64, Vec<(f64, f64)>)> = None;
    let (mut output_variance, mut input_variance) = (0., 0.);
    let mut complex_solves = 0;
    for &f in frequencies {
        let system = crate::solver_contract::SparseComplexSystem::from_real_parts(
            &g,
            &c,
            std::f64::consts::TAU * f,
        )?;
        let (gain, _, _) = crate::ac::solve_verified_system(&system, &excitation, solver)?;
        complex_solves += 1;
        let gain = voltage_complex(&gain, output_p) - voltage_complex(&gain, output_n);
        let log_gain = log_magnitude(gain).ok_or_else(|| {
            SimError::new(
                ErrorCode::Unsupported,
                "zero or nonfinite noise input transfer",
            )
        })?;
        let mut powers = Vec::new();
        let (mut out, mut referred) = (0., 0.);
        for &(source_p, source_n, white, flicker_log, ef) in &sources {
            let mut rhs = vec![Complex64::new(0., 0.); plan.unknown_count()];
            if let Some(i) = source_p.unknown() {
                rhs[i].re -= 1.;
            }
            if let Some(i) = source_n.unknown() {
                rhs[i].re += 1.;
            }
            let (values, _, _) = crate::ac::solve_verified_system(&system, &rhs, solver)?;
            complex_solves += 1;
            let transfer = voltage_complex(&values, output_p) - voltage_complex(&values, output_n);
            let flicker = match flicker_log {
                None => 0.,
                Some(log) => finite_power(log - ef * f.ln())?,
            };
            for source in [white, flicker] {
                let output = transfer_power(source, transfer)?;
                let input = if output == 0. {
                    0.
                } else {
                    finite_power(output.ln() - 2. * log_gain)?
                };
                out += output;
                referred += input;
                powers.push((output, input));
            }
        }
        if !out.is_finite() || !referred.is_finite() {
            return Err(SimError::new(
                ErrorCode::NumericalFailure,
                "noise power sum overflow",
            ));
        }
        if let Some((old_f, old_powers)) = &previous {
            for ((old_out, old_in), (new_out, new_in)) in old_powers.iter().zip(&powers) {
                output_variance += integrate_component(*old_out, *new_out, *old_f, f)?;
                input_variance += integrate_component(*old_in, *new_in, *old_f, f)?;
            }
        }
        if !output_variance.is_finite() || !input_variance.is_finite() {
            return Err(SimError::new(
                ErrorCode::NumericalFailure,
                "integrated noise sum overflow",
            ));
        }
        samples.push(NoiseSample {
            frequency_hz: f,
            output_density: out.sqrt(),
            input_density: referred.sqrt(),
        });
        previous = Some((f, powers));
    }
    Ok(NoiseResult {
        samples,
        output_total: output_variance.sqrt(),
        input_total: input_variance.sqrt(),
        output_unit: "V",
        input_unit,
        representation: "amplitude_density",
        bias,
        complex_solves,
    })
}
fn voltage_complex(x: &[Complex64], node: NodeId) -> Complex64 {
    node.unknown().map_or(Complex64::new(0., 0.), |i| x[i])
}
