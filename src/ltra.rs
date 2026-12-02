//! Exact uniform, reciprocal RL(C) line in SI units. No lumped approximation.
//! Ports are differential and retain independent common-mode voltages.
use crate::error::{SimError, SimResult};
use num_complex::Complex64 as C;
use serde::{Deserialize, Serialize};

/// Native accepted-history controls, distinct from the electrical R/L/C law.
/// Compact tolerances also constrain impulse-response steps when compaction is off.
#[derive(Debug, Clone, Copy, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct HistoryControls {
    pub breakpoint_relative_tolerance: f64,
    pub breakpoint_absolute_tolerance: f64,
    pub compact_relative_tolerance: f64,
    pub compact_absolute_tolerance: f64,
    pub step_limit: bool,
    pub trunc_dont_cut: bool,
}
impl Default for HistoryControls {
    fn default() -> Self {
        Self {
            breakpoint_relative_tolerance: 1.,
            breakpoint_absolute_tolerance: 1.,
            compact_relative_tolerance: 1e-3,
            compact_absolute_tolerance: 1e-12,
            step_limit: true,
            trunc_dont_cut: false,
        }
    }
}
impl HistoryControls {
    /// Validate finite nonnegative control bounds; profile admission is separate.
    pub fn validate(&self) -> SimResult<()> {
        if [
            self.breakpoint_relative_tolerance,
            self.breakpoint_absolute_tolerance,
            self.compact_relative_tolerance,
            self.compact_absolute_tolerance,
        ]
        .iter()
        .any(|x| !x.is_finite() || *x < 0.)
        {
            return Err(SimError::invalid("invalid LTRA history controls"));
        }
        Ok(())
    }
}

/// Per-unit-length series resistance/inductance and shunt capacitance; G=0.
/// Positive R avoids the lossless DC singular limit. Native transient history is owned separately.
#[derive(Debug, Clone, Copy, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Model {
    pub resistance: f64,
    pub inductance: f64,
    pub capacitance: f64,
    pub length: f64,
}
impl Model {
    /// Reject invalid physical parameters and unrepresentable DC conductance.
    pub fn validate(&self) -> SimResult<()> {
        if [self.resistance, self.capacitance, self.length]
            .iter()
            .any(|v| !v.is_finite() || *v <= 0.)
            || !self.inductance.is_finite()
            || self.inductance < 0.
            || !(self.resistance * self.length).is_finite()
            || !self.dc_conductance().is_finite()
            || self.dc_conductance() <= 0.
        {
            return Err(SimError::invalid(
                "LTRA requires finite R>0, C>0, LEN>0, L>=0, G=0",
            ));
        }
        Ok(())
    }
    /// DC conductance between the two differential ports, never their commons.
    pub fn dc_conductance(&self) -> f64 {
        1. / (self.resistance * self.length)
    }
    /// Returns [Y11=Y22, Y12=Y21], currents entering both positive terminals.
    /// Uses a local series at z=0 and decaying exponentials for long lines,
    /// avoiding cancellation in sinh(z) and overflow in exp(+z).
    pub fn admittance(&self, omega: f64) -> SimResult<[C; 2]> {
        self.validate()?;
        if !omega.is_finite() || omega < 0. {
            return Err(SimError::invalid("invalid LTRA angular frequency"));
        }
        if omega == 0. {
            return Ok([
                C::new(self.dc_conductance(), 0.),
                C::new(-self.dc_conductance(), 0.),
            ]);
        }
        let series = C::new(self.resistance, omega * self.inductance);
        let shunt = C::new(0., omega * self.capacitance);
        let z = (series * shunt).sqrt() * self.length;
        let y = if z.norm() < 1e-3 {
            let z2 = z * z;
            let z4 = z2 * z2;
            let z6 = z4 * z2;
            let scale = C::new(1., 0.) / (series * self.length);
            [
                scale * (C::new(1., 0.) + z2 / 3. - z4 / 45. + z6 * (2. / 945.)),
                -scale * (C::new(1., 0.) - z2 / 6. + z4 * (7. / 360.) - z6 * (31. / 15120.)),
            ]
        } else {
            let y0 = (shunt / series).sqrt();
            let e = (-z).exp();
            let q = e * e;
            [
                y0 * (C::new(1., 0.) + q) / (C::new(1., 0.) - q),
                -2. * y0 * e / (C::new(1., 0.) - q),
            ]
        };
        if !z.re.is_finite()
            || !z.im.is_finite()
            || y.iter().any(|v| !v.re.is_finite() || !v.im.is_finite())
        {
            return Err(SimError::invalid("LTRA admittance overflow"));
        }
        Ok(y)
    }
}

/// Differential-to-terminal transformation B^T Y B, with exact port order.
pub(crate) fn terminal_stamps(nodes: [crate::ids::NodeId; 4], y: [C; 2]) -> Vec<(usize, usize, C)> {
    let mut out = Vec::with_capacity(16);
    for (a, na) in nodes.iter().enumerate() {
        for (b, nb) in nodes.iter().enumerate() {
            if let (Some(row), Some(col)) = (na.unknown(), nb.unknown()) {
                let sign = if a % 2 == b % 2 { 1. } else { -1. };
                out.push((row, col, sign * y[if a / 2 == b / 2 { 0 } else { 1 }]));
            }
        }
    }
    out
}

/// Add exact frequency-domain line values to a base assembled WITHOUT DC lines.
/// Recanonicalization retains newly present slots even if their DC sum was zero.
pub(crate) fn ac_system(
    base: crate::solver_contract::SparseComplexSystem,
    circuit: &crate::circuit::Circuit,
    omega: f64,
) -> SimResult<crate::solver_contract::SparseComplexSystem> {
    if !circuit
        .elements
        .iter()
        .any(|e| matches!(e, crate::circuit::Element::Ltra { .. }))
    {
        return Ok(base);
    }
    // Column-major keys publish canonical CSC in one ordered traversal.
    let mut entries: std::collections::BTreeMap<(usize, usize), C> = base
        .pattern()
        .slots()
        .zip(base.values())
        .map(|((r, c), v)| ((c, r), *v))
        .collect();
    for e in &circuit.elements {
        if let crate::circuit::Element::Ltra {
            p,
            n,
            p2,
            n2,
            model,
            ..
        } = e
        {
            let ac = terminal_stamps([*p, *n, *p2, *n2], model.admittance(omega)?);
            for (r, c, new) in ac {
                *entries.entry((c, r)).or_default() += new;
            }
        }
    }
    let n = base.pattern().dimension();
    let mut pointers = vec![0];
    let mut rows = Vec::new();
    let mut values = Vec::new();
    let mut column = 0;
    for ((c, r), v) in entries {
        while column < c {
            pointers.push(rows.len());
            column += 1;
        }
        rows.push(r);
        values.push(v);
    }
    while column < n {
        pointers.push(rows.len());
        column += 1;
    }
    crate::solver_contract::SparseComplexSystem::new(
        crate::sparse::CscPattern::new(n, pointers, rows)?,
        values,
    )
}
