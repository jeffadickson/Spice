//! Bounded behavioral import of Xyce7.10 ERROPTION=1 for zero-Newton RC.
//! This reuses the configured integrator; it is not Xyce method equivalence.
use crate::{
    circuit::Element,
    compile::CompiledCircuit,
    configured::TransientConfig,
    error::{ErrorCode, SimError, SimResult},
    sources::BoundSources,
    waveform::Waveform,
};
use serde::{Deserialize, Serialize};
/// Explicit opt-in to the qualified zero-Newton specialization, never inferred.
#[derive(Clone, Copy, Debug, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum IterationControl {
    Xyce710Linear,
}
/// Applied proposal constants and unavailable-LTE scope, retained in results.
#[derive(Debug, Serialize)]
pub struct IterationControlReport {
    pub policy: &'static str,
    pub nonlinear_iterations_per_step: usize,
    pub growth_factor: f64,
    pub minimum_steps_between_breakpoints: usize,
    pub initial_span_factor: f64,
    pub restart_saved_step_factor: f64,
    pub minimum_step_policy: &'static str,
    pub lte_evaluated: bool,
    pub restart_rule: &'static str,
}
pub(crate) fn report() -> IterationControlReport {
    IterationControlReport {
        policy: "xyce710_linear",
        nonlinear_iterations_per_step: 0,
        growth_factor: 2.,
        minimum_steps_between_breakpoints: 10,
        initial_span_factor: 0.005,
        restart_saved_step_factor: 0.1,
        minimum_step_policy: "finite_representable_progress_or_refusal",
        lte_evaluated: false,
        restart_rule: "min(previous_actual_step,0.1*min(saved_proposal,next_event_span),authored_maximum,next_event_span/10)",
    }
}
pub(crate) fn validate(plan: &CompiledCircuit, options: &TransientConfig) -> SimResult<()> {
    if options.initial_state.is_some()
        || options.initial_newton.is_some()
        || plan.circuit.elements.iter().any(|e| {
            !matches!(
                e,
                Element::Resistor { .. }
                    | Element::Capacitor { .. }
                    | Element::Voltage { .. }
                    | Element::Current { .. }
            )
        })
        || options.sources.iter().any(|s| !match &s.waveform {
            Waveform::Constant { .. } => true,
            Waveform::Exponential {
                initial,
                pulsed,
                rise_delay_s,
                fall_delay_s,
                ..
            } => initial == pulsed || *rise_delay_s > 0. && *fall_delay_s > 0.,
            _ => false,
        })
    {
        return Err(SimError::new(
            ErrorCode::Unsupported,
            "iteration control requires OP linear RC and initially constant independent EXP/constant sources",
        ));
    }
    Ok(())
}
pub(crate) fn span(options: &TransientConfig, sources: &BoundSources, time: f64) -> SimResult<f64> {
    let end = sources
        .next_breakpoint(time, options.stop_s)
        .into_iter()
        .chain(options.breakpoints_s.iter().copied().filter(|t| *t > time))
        .fold(options.stop_s, f64::min);
    let span = end - time;
    if !span.is_finite() || span <= 0. {
        return Err(SimError::new(
            ErrorCode::NumericalFailure,
            "iteration event span cannot advance",
        ));
    }
    Ok(span)
}
pub(crate) fn positive(value: f64) -> SimResult<f64> {
    if !value.is_finite() || value <= 0. {
        Err(SimError::new(
            ErrorCode::NumericalFailure,
            "iteration step is not finite and positive",
        ))
    } else {
        Ok(value)
    }
}
pub(crate) fn grow(step: f64, cap: f64) -> SimResult<f64> {
    positive(step)?;
    positive(cap)?;
    positive(if step >= cap / 2. { cap } else { 2. * step })
}
/// Bound the actual representable interval, not only the proposed duration.
/// A single downward endpoint adjustment handles addition rounding; inability
/// to advance within the authored cap is a refusal, never a hidden step floor.
pub(crate) fn endpoint(time: f64, proposal: f64, cap: f64, stop: f64) -> SimResult<f64> {
    if !time.is_finite() || time < 0. || !stop.is_finite() || stop <= time {
        return Err(SimError::invalid("invalid iteration endpoint domain"));
    }
    positive(proposal)?;
    positive(cap)?;
    let limit = proposal.min(cap);
    let remaining = stop - time;
    let mut end = if limit >= remaining {
        stop
    } else {
        (time + limit).min(stop)
    };
    if end - time > limit {
        end = end.next_down();
    }
    if !end.is_finite() || end <= time || end > stop || end - time > limit {
        return Err(SimError::new(
            ErrorCode::NumericalFailure,
            "iteration cap has no representable advancing endpoint",
        ));
    }
    Ok(end)
}
#[cfg(test)]
mod endpoint_tests {
    use super::*;
    #[test]
    fn sub_ulp_proposal_refuses_instead_of_enlarging_the_step() {
        let ulp = 1_f64.next_up() - 1.;
        assert!(endpoint(1., 0.9 * ulp, 0.9 * ulp, 2.).is_err());
    }
    #[test]
    fn rounded_up_addition_is_lowered_only_within_a_finite_positive_cap() {
        let ulp = 1_f64.next_up() - 1.;
        let end = endpoint(1., 1.5 * ulp, 1.5 * ulp, 2.).unwrap();
        assert_eq!(end, 1_f64.next_up());
        assert!(end - 1. <= 1.5 * ulp);
    }
    #[test]
    fn stop_is_clipped_before_a_potential_addition_overflow() {
        assert_eq!(
            endpoint(f64::MAX / 2., f64::MAX, f64::MAX, f64::MAX).unwrap(),
            f64::MAX
        );
    }
    #[test]
    fn exact_stop_and_invalid_domains_remain_distinct() {
        let ulp = 1_f64.next_up() - 1.;
        assert_eq!(
            endpoint(1., ulp, ulp, 1_f64.next_up()).unwrap(),
            1_f64.next_up()
        );
        for (time, stop) in [(f64::NAN, 2.), (-1., 2.), (1., 1.), (1., f64::INFINITY)] {
            assert!(endpoint(time, ulp, ulp, stop).is_err());
        }
    }
}
