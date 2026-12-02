use crate::{
    api::AcSourcePhasor,
    circuit::Element,
    compile::CompiledCircuit,
    error::{ErrorCode, SimError, SimResult},
    linalg::LinearSolver,
    solver_contract::SparseComplexSystem,
};
use num_complex::Complex64;
use serde::Serialize;
#[derive(Debug, Clone, Serialize)]
pub struct ComplexValue {
    pub real: f64,
    pub imag: f64,
}
#[derive(Debug, Clone, Serialize)]
pub struct AcSample {
    pub frequency_hz: f64,
    pub values: Vec<ComplexValue>,
}
/// One request-local small-signal sweep and the verified bias used to form its
/// Jacobians. Derived currents must use this same state, not solve another OP.
pub(crate) struct AcSweep {
    pub samples: Vec<AcSample>,
    pub bias: Option<Vec<f64>>,
}
/// Real rhs values are small-signal source amplitudes in this reference profile.
pub fn ac(
    plan: &CompiledCircuit,
    frequencies: &[f64],
    solver: &dyn LinearSolver,
) -> SimResult<Vec<AcSample>> {
    ac_with_source_phasors(plan, frequencies, &[], solver)
}

/// Solve a small-signal AC grid with optional complex independent-source values.
pub fn ac_with_source_phasors(
    plan: &CompiledCircuit,
    frequencies: &[f64],
    source_phasors: &[AcSourcePhasor],
    solver: &dyn LinearSolver,
) -> SimResult<Vec<AcSample>> {
    Ok(ac_with_source_phasors_detailed(plan, frequencies, source_phasors, solver)?.samples)
}

/// Retain ownership of the physical linearization point for API observables.
/// It never escapes into a process-global or cross-request cache.
pub(crate) fn ac_with_source_phasors_detailed(
    plan: &CompiledCircuit,
    frequencies: &[f64],
    source_phasors: &[AcSourcePhasor],
    solver: &dyn LinearSolver,
) -> SimResult<AcSweep> {
    plan.require_ac_native_models()?;
    if !plan.behaviors.is_empty() {
        return Err(SimError::new(ErrorCode::Unsupported,"behavioral voltage AC derivative qualification remains unavailable"));
    }
    if frequencies.is_empty() || frequencies.len() > 10_000 {
        return Err(SimError::invalid("AC grid must contain 1..10000 points"));
    }
    let n = plan.conductance.n;
    if source_phasors.len() > 128 {
        return Err(SimError::invalid("AC source phasor budget exceeded"));
    }
    // Validate the entire request before any DC bias or provider work.
    if n * frequencies.len() > 1_000_000 {
        return Err(SimError::new(
            ErrorCode::ResourceExhausted,
            "AC retained scalar budget exceeded",
        ));
    }
    for &frequency in frequencies {
        if !frequency.is_finite() || frequency < 0. {
            return Err(SimError::invalid(
                "AC frequency must be finite and nonnegative",
            ));
        }
        if !(std::f64::consts::TAU * frequency).is_finite() {
            return Err(SimError::invalid("AC angular frequency overflow"));
        }
    }
    let mut overrides = std::collections::BTreeMap::new();
    for phasor in source_phasors {
        if phasor.id.is_empty()
            || !phasor.real.is_finite()
            || !phasor.imag.is_finite()
            || overrides
                .insert(phasor.id.as_str(), Complex64::new(phasor.real, phasor.imag))
                .is_some()
        {
            return Err(SimError::invalid("invalid or duplicate AC source phasor"));
        }
        if !plan.circuit.elements.iter().any(|element| {
            element.id() == phasor.id
                && matches!(element, Element::Voltage { .. } | Element::Current { .. })
        }) {
            return Err(SimError::invalid(
                "AC phasor must target an independent source",
            ));
        }
    }
    // Assemble from the selected amplitudes, never subtract the nominal value
    // from an already assembled RHS: that loses small overrides by cancellation.
    // The raw API retains its historical nominal-as-AC-amplitude convention.
    let mut rhs = vec![Complex64::new(0., 0.); n];
    for element in &plan.circuit.elements {
        match element {
            Element::Voltage { id, volts, .. } => {
                let row = plan
                    .branch_index(id)
                    .ok_or_else(|| SimError::invalid("missing AC voltage-source branch"))?;
                rhs[row] = overrides
                    .get(id.as_str())
                    .copied()
                    .unwrap_or(Complex64::new(*volts, 0.));
            }
            Element::Current { id, p, n, amps } => {
                let amplitude = overrides
                    .get(id.as_str())
                    .copied()
                    .unwrap_or(Complex64::new(*amps, 0.));
                if let Some(row) = p.unknown() {
                    rhs[row] -= amplitude;
                }
                if let Some(row) = n.unknown() {
                    rhs[row] += amplitude;
                }
            }
            _ => {}
        }
    }
    if rhs
        .iter()
        .any(|value| !value.re.is_finite() || !value.im.is_finite())
    {
        return Err(SimError::invalid("AC source assembly overflow"));
    }
    // DC bias still uses bounded dense Newton assembly. Incremental matrices
    // are CSC; the selected provider uses its direct CSC path or its documented
    // same-provider dense adapter. This does not imply sparse OP or GPU assembly.
    let bias = if plan.has_nonlinear_devices() {
        Some(crate::dc::operating_point(plan, solver)?)
    } else { None };
    // Never subtract a line's DC stamp from an already rounded global sum:
    // a large 1/(R*LEN) can erase finite loads before that subtraction.
    let mut ac_plan;
    let base_plan=if let Some(base)=&plan.conductance_without_lines {
        ac_plan=plan.clone();
        ac_plan.conductance_sparse=base.clone();
        ac_plan.conductance=base.to_dense()?;
        &ac_plan
    } else {plan};
    let (conductance_sparse, charge_sparse) = if let Some(bias) = bias.as_deref() {
        crate::newton::bias_matrices_csc(base_plan,bias)?
    } else {
        (
            base_plan.conductance_sparse().clone(),
            plan.charge_sparse().clone(),
        )
    };
    let mut output = Vec::with_capacity(frequencies.len());
    for &frequency in frequencies {
        let omega = std::f64::consts::TAU * frequency;
        let system = crate::ltra::ac_system(
            SparseComplexSystem::from_real_parts(&conductance_sparse, &charge_sparse, omega)?,
            &plan.circuit,omega)?;
        let (x,direct,backward_error)=solve_verified_system(&system,&rhs,solver)?;
        tracing::debug!(
            frequency_hz = frequency,
            direct_sparse = direct,
            backward_error,
            "ac_point_completed"
        );
        output.push(AcSample {
            frequency_hz: frequency,
            values: x
                .iter()
                .map(|v| ComplexValue {
                    real: v.re,
                    imag: v.im,
                })
                .collect(),
        });
    }
    Ok(AcSweep { samples: output, bias })
}

/// Independently check componentwise backward error by traversing canonical
/// sparse coefficients. Vendor success and vector finiteness alone are insufficient.
pub fn verify_complex_system(
    system: &SparseComplexSystem,
    rhs: &[Complex64],
    values: &[Complex64],
) -> SimResult<f64> {
    crate::solver_contract::verify_complex_solution(system, rhs, values)
}

/// Same-provider verified AC solve shared by deterministic and noise drivers.
pub(crate) fn solve_verified_system(system:&SparseComplexSystem,rhs:&[Complex64],solver:&dyn LinearSolver)->SimResult<(Vec<Complex64>,bool,f64)> {
    system.validate_complex_rhs(rhs)?;
        let (x, direct) = match solver.solve_complex_csc(system, rhs) {
            Ok(values) => (values, true),
            Err(error) if error.code == ErrorCode::Unsupported => {
                // Fallback adapters must receive the same complete complex line law.
                let mut conductance=crate::linalg::Matrix::zeros(system.pattern().dimension())?;
                let mut imag=crate::linalg::Matrix::zeros(system.pattern().dimension())?;
                for ((row,col),value) in system.pattern().slots().zip(system.values()) {
                    conductance.values[row*system.pattern().dimension()+col]=value.re;
                    imag.values[row*system.pattern().dimension()+col]=value.im;
                }
                (solver.solve_complex_rhs(&conductance, &imag, rhs)?, false)
            }
            Err(error) => return Err(error),
        };
        let backward_error = verify_complex_system(system, rhs, &x)?;
    Ok((x,direct,backward_error))
}
