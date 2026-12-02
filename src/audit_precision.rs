//! Bounded representation intervals for linear RC KCL, not new audit tolerances.
//! Model parameters and the actual accepted interval are held fixed. The envelope
//! covers returned-state rounding cells and the owned audit's arithmetic only;
//! it is not a bound on integration error, source libm, or nonlinear model laws.
use super::*;

fn unavailable() -> SimError {
    SimError::new(
        crate::error::ErrorCode::Unsupported,
        "finite linear RC representation uncertainty is unavailable",
    )
}

/// Upper radius of a nearest-rounding cell. Adjacent spacing is asymmetric at
/// powers of two; the larger side is conservative. At finite extrema use the
/// finite neighbor. Half a minimum subnormal rounds upward to that subnormal.
fn cell(x: f64) -> Option<f64> {
    if !x.is_finite() {
        return None;
    }
    let up = x.next_up();
    let down = x.next_down();
    let a = if up.is_finite() { up - x } else { 0. };
    let b = if down.is_finite() { x - down } else { 0. };
    let half = 0.5 * a.max(b);
    Some(if half == 0. { 0_f64.next_up() } else { half })
}

// Positive arithmetic is outward rounded. Exact zero/identity cases avoid
// inventing uncertainty for a reference ground or a mathematically zero term.
fn upper(x: f64) -> Option<f64> {
    if !x.is_finite() || x < 0. {
        return None;
    }
    let bound = x.next_up();
    bound.is_finite().then_some(bound)
}
fn add(a: f64, b: f64) -> Option<f64> {
    if a == 0. {
        return Some(b);
    }
    if b == 0. {
        return Some(a);
    }
    upper(a + b)
}
fn mul(a: f64, b: f64) -> Option<f64> {
    if a == 0. || b == 0. {
        return Some(0.);
    }
    if a == 1. {
        return Some(b);
    }
    if b == 1. {
        return Some(a);
    }
    upper(a * b)
}
fn div(a: f64, b: f64) -> Option<f64> {
    if a == 0. {
        return Some(0.);
    }
    if b == 1. {
        return Some(a);
    }
    upper(a / b)
}
fn sum(values: &[f64]) -> Option<f64> {
    values
        .iter()
        .try_fold(0., |total, value| add(total, *value))
}
fn mul_div(a: f64, b: f64, denominator: f64) -> Option<f64> {
    // Every association is independently an upper bound. Their finite minimum
    // avoids an unnecessary C*U or C/h overflow without an infinite allowance.
    [
        mul(a, b).and_then(|v| div(v, denominator)),
        div(a, denominator).and_then(|v| mul(v, b)),
        div(b, denominator).and_then(|v| mul(a, v)),
    ]
    .into_iter()
    .flatten()
    .min_by(f64::total_cmp)
}
fn node_cell(state: &[f64], node: crate::ids::NodeId) -> Option<f64> {
    if node.0 == 0 {
        Some(0.)
    } else {
        cell(voltage(state, node))
    }
}
fn midpoint_cell(before: f64, after: f64, mid: f64) -> Option<f64> {
    // Multiplication by one half may itself underflow; include its rounding.
    sum(&[
        mul(0.5, cell(before)?)?,
        mul(0.5, cell(after)?)?,
        cell(0.5 * before)?,
        cell(0.5 * after)?,
        cell(mid)?,
    ])
}

fn classify(check: &mut Check, uncertainty: f64) {
    let (Some(residual), Some(tolerance)) = (check.discrepancy, check.tolerance) else {
        return;
    };
    // A nonfinite actual discrepancy/bound remains a failure, never an interval
    // escape hatch. Callers obtain only finite nonnegative uncertainty bounds.
    if !residual.is_finite() || !tolerance.is_finite() || tolerance < 0. {
        return;
    }
    let magnitude = residual.abs();
    check.status = if add(magnitude, uncertainty).is_some_and(|v| v <= tolerance) {
        CheckStatus::Passed
    } else if add(tolerance, uncertainty).is_some_and(|v| magnitude > v) {
        CheckStatus::Failed
    } else {
        CheckStatus::NotChecked
    };
    check.reason = Some(format!(
        "linear RC endpoint representation and audit arithmetic interval; uncertainty_bound_a={uncertainty:e}; unchanged tolerance and measured discrepancy retained; {:?} does not bound integration or source/model error",
        check.status
    ));
}

/// Classify capacitor-incident KCL only for independent-source linear RC
/// circuits. Unsupported device families retain their existing strict checks.
/// `evaluated` is the endpoint (BE) or actual arithmetic midpoint (TR).
pub(super) fn apply(
    circuit: &Circuit,
    before: &[f64],
    after: &[f64],
    evaluated: &[f64],
    h: f64,
    trapezoidal: bool,
    currents: &[f64],
    checks: &mut [Check],
) -> SimResult<()> {
    if !h.is_finite() || h <= 0. {
        return Err(SimError::invalid("invalid RC audit interval"));
    }
    if !circuit
        .elements
        .iter()
        .any(|e| matches!(e, Element::Capacitor { .. }))
        || circuit.elements.iter().any(|e| {
            !matches!(
                e,
                Element::Resistor { .. }
                    | Element::Capacitor { .. }
                    | Element::Voltage { .. }
                    | Element::Current { .. }
            )
        })
    {
        return Ok(());
    }
    if currents.iter().any(|v| !v.is_finite())
        || checks
            .iter()
            .any(|c| c.id.starts_with("kcl:") && (c.discrepancy.is_none() || c.tolerance.is_none()))
    {
        return Ok(()); // Preserve actual nonfinite failures.
    }
    let mut affected = vec![false; circuit.nodes.len()];
    let mut uncertainty = vec![0.; circuit.nodes.len()];
    let mut reduction = vec![0.; circuit.nodes.len()];
    for (element, current) in circuit.elements.iter().zip(currents) {
        let (p, n) = element.terminals();
        let bound = (|| -> Option<f64> {
            Some(match element {
                Element::Capacitor { farads, .. } => {
                    affected[p.0] = true;
                    affected[n.0] = true;
                    let a = voltage(after, p) - voltage(after, n);
                    let b = voltage(before, p) - voltage(before, n);
                    let d = a - b;
                    let product = farads * d;
                    let delta = sum(&[
                        node_cell(after, p)?,
                        node_cell(after, n)?,
                        node_cell(before, p)?,
                        node_cell(before, n)?,
                        cell(a)?,
                        cell(b)?,
                        cell(d)?,
                    ])?;
                    sum(&[
                        mul_div(*farads, delta, h)?,
                        div(cell(product)?, h)?,
                        cell(*current)?,
                    ])?
                }
                Element::Resistor { ohms, .. } => {
                    let radius = |node: crate::ids::NodeId| -> Option<f64> {
                        if node.0 == 0 {
                            Some(0.)
                        } else if trapezoidal {
                            midpoint_cell(
                                voltage(before, node),
                                voltage(after, node),
                                voltage(evaluated, node),
                            )
                        } else {
                            node_cell(after, node)
                        }
                    };
                    let delta = voltage(evaluated, p) - voltage(evaluated, n);
                    sum(&[
                        div(sum(&[radius(p)?, radius(n)?, cell(delta)?])?, *ohms)?,
                        cell(*current)?,
                    ])?
                }
                Element::Voltage { id, .. } => {
                    if trapezoidal {
                        midpoint_cell(
                            branch_current(circuit, before, id).ok()?,
                            branch_current(circuit, after, id).ok()?,
                            *current,
                        )?
                    } else {
                        cell(*current)?
                    }
                }
                Element::Current { .. } => 0., // Declared/effective model input held fixed.
                _ => unreachable!("bounded RC profile checked above"),
            })
        })()
        .ok_or_else(unavailable)?;
        // Reproduce the KCL reduction order, bounding each floating addition.
        for (node, term) in [(p, *current), (n, -*current)] {
            let old = reduction[node.0];
            reduction[node.0] += term;
            let rounded = if old == 0. || term == 0. {
                0.
            } else {
                cell(reduction[node.0]).ok_or_else(unavailable)?
            };
            uncertainty[node.0] =
                sum(&[uncertainty[node.0], bound, rounded]).ok_or_else(unavailable)?;
        }
    }
    for (index, node) in circuit.nodes.iter().enumerate() {
        if affected[index] {
            if let Some(check) = checks.iter_mut().find(|c| c.id == format!("kcl:{node}")) {
                classify(check, uncertainty[index]);
            }
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn neighbor_cells_cover_sign_power_boundaries_and_subnormal_rounding() {
        let tiny = 0_f64.next_up();
        for x in [
            0.,
            -0.,
            tiny,
            -tiny,
            f64::MIN_POSITIVE,
            1.,
            -1.,
            2.,
            -2.,
            f64::MAX,
            -f64::MAX,
        ] {
            let radius = cell(x).unwrap();
            assert!(radius.is_finite() && radius > 0.);
            for neighbor in [x.next_down(), x.next_up()] {
                if neighbor.is_finite() {
                    assert!(radius >= 0.5 * (neighbor - x).abs());
                }
            }
        }
        assert_eq!(cell(0.), Some(tiny));
        assert_eq!(cell(1.), Some(f64::EPSILON / 2.));
        assert_eq!(cell(-1.), cell(1.));
        assert!(cell(f64::NAN).is_none());
        assert!(cell(f64::INFINITY).is_none());
    }
    #[test]
    fn outward_positive_operations_preserve_underflow_and_scaled_finite_bounds() {
        let tiny = 0_f64.next_up();
        assert_eq!(mul(tiny, 0.5), Some(tiny));
        assert_eq!(div(tiny, 2.), Some(tiny));
        assert_eq!(mul(0., f64::MAX), Some(0.));
        assert_eq!(add(0., f64::MAX), Some(f64::MAX));
        let bound = mul_div(1e300, 1e300, 1e300).unwrap();
        assert!(bound >= 1e300 && bound < 1.00000000000001e300);
        assert!(mul_div(f64::MAX, f64::MAX, tiny).is_none());
    }
    #[test]
    fn interval_classification_never_turns_ambiguity_into_pass_or_hides_large_fault() {
        let mut check = Check::measured("kcl:x", 0.5, 1., "A");
        classify(&mut check, 0.25);
        assert_eq!(check.status, CheckStatus::Passed);
        let mut check = Check::measured("kcl:x", 1., 1., "A");
        classify(&mut check, 0.25);
        assert_eq!(check.status, CheckStatus::NotChecked);
        assert_eq!(check.discrepancy, Some(1.));
        assert_eq!(check.tolerance, Some(1.));
        let mut check = Check::measured("kcl:x", 1.5, 1., "A");
        classify(&mut check, 0.25);
        assert_eq!(check.status, CheckStatus::Failed);
        let threshold = add(1., 0.25).unwrap();
        let mut edge = Check::measured("kcl:x", threshold, 1., "A");
        classify(&mut edge, 0.25);
        assert_eq!(edge.status, CheckStatus::NotChecked);
        let mut beyond = Check::measured("kcl:x", threshold.next_up(), 1., "A");
        classify(&mut beyond, 0.25);
        assert_eq!(beyond.status, CheckStatus::Failed);
        let mut invalid = Check::measured("kcl:x", f64::INFINITY, 1., "A");
        classify(&mut invalid, 1.);
        assert_eq!(invalid.status, CheckStatus::Failed);
        assert!(invalid.discrepancy.is_none());
    }
}
