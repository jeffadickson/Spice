use crate::error::{SimError, SimResult};
use serde::{Deserialize, Serialize};
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Point {
    pub time_s: f64,
    pub value: f64,
}
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(tag = "kind", rename_all = "snake_case", deny_unknown_fields)]
pub enum Waveform {
    /// Independent source law evaluated at actual seconds. No pre-sampling,
    /// circuit-voltage surrogate or unreported discontinuity is introduced.
    TimeExpression { expression: crate::expression::Expr },
    /// Delayed FM with explicit hertz/radian parameters; zero through the delay.
    FrequencyModulated {
        offset: f64,
        amplitude: f64,
        carrier_hz: f64,
        modulation_index: f64,
        modulation_hz: f64,
        delay_s: f64,
        modulation_phase_rad: f64,
        carrier_phase_rad: f64,
    },
    /// Delayed AM; offset and both modulation amplitudes retain source SI units.
    AmplitudeModulated {
        offset: f64,
        modulation_offset: f64,
        modulation_amplitude: f64,
        modulation_hz: f64,
        carrier_hz: f64,
        delay_s: f64,
        modulation_phase_rad: f64,
        carrier_phase_rad: f64,
    },
    Constant {
        value: f64,
    },
    Pwl {
        points: Vec<Point>,
    },
    Sine {
        offset: f64,
        amplitude: f64,
        frequency_hz: f64,
        phase_rad: f64,
    },
    /// Delayed, exponentially damped sinusoid with a phase in radians.
    DampedSine {
        offset: f64,
        amplitude: f64,
        frequency_hz: f64,
        delay_s: f64,
        damping_per_s: f64,
        phase_rad: f64,
    },
    /// Bounded SPICE-style pulse with explicit edge durations in seconds.
    Pulse {
        low: f64,
        high: f64,
        delay_s: f64,
        rise_s: f64,
        fall_s: f64,
        width_s: f64,
        period_s: f64,
    },
    /// SPICE EXP source: an exponential rise followed by an exponential return.
    Exponential {
        initial: f64,
        pulsed: f64,
        rise_delay_s: f64,
        rise_tau_s: f64,
        fall_delay_s: f64,
        fall_tau_s: f64,
    },
}
impl Waveform {
    pub fn validate(&self) -> SimResult<()> {
        match self {
            Self::TimeExpression { expression } => {
                expression.validate()?;
                fn smooth(e: &crate::expression::Expr) -> SimResult<()> {
                    use crate::expression::Expr;
                    match e {
                        Expr::Abs(_) | Expr::Floor(_) | Expr::Ceil(_) | Expr::Truncate(_) | Expr::NearestEven(_) | Expr::Min(..) | Expr::Max(..) =>
                            Err(SimError::invalid("time expression discontinuity requires a breakpoint contract")),
                        Expr::Add(a,b) | Expr::Multiply(a,b) | Expr::Divide(a,b) => { smooth(a)?; smooth(b) },
                        Expr::Exp(a) | Expr::Log(a) | Expr::Asin(a) | Expr::Acos(a) |
                        Expr::Sin(a) | Expr::Cos(a) | Expr::Tan(a) | Expr::Atan(a) | Expr::Sqrt(a) => smooth(a),
                        Expr::Constant(_) | Expr::Input => Ok(()),
                    }
                }
                // The prior structure check bounds this walk's recursion. The
                // actual zero-time bias must also have a finite value/slope.
                smooth(expression)?;
                expression.evaluate(0.0)?;
                Ok(())
            }
            Self::FrequencyModulated {
                offset,
                amplitude,
                carrier_hz,
                modulation_index,
                modulation_hz,
                delay_s,
                modulation_phase_rad,
                carrier_phase_rad,
            } if [
                *offset,
                *amplitude,
                *carrier_hz,
                *modulation_index,
                *modulation_hz,
                *delay_s,
                *modulation_phase_rad,
                *carrier_phase_rad,
            ]
            .iter()
            .any(|v| !v.is_finite())
                || *carrier_hz <= 0.
                || *modulation_hz <= 0.
                || *delay_s < 0.
                || *modulation_index < 0.
                || *modulation_index > carrier_hz / modulation_hz =>
            {
                Err(SimError::invalid(
                    "invalid frequency-modulated source parameters",
                ))
            }
            Self::AmplitudeModulated {
                offset,
                modulation_offset,
                modulation_amplitude,
                carrier_hz,
                modulation_hz,
                delay_s,
                modulation_phase_rad,
                carrier_phase_rad,
            } if [
                *offset,
                *modulation_offset,
                *modulation_amplitude,
                *carrier_hz,
                *modulation_hz,
                *delay_s,
                *modulation_phase_rad,
                *carrier_phase_rad,
            ]
            .iter()
            .any(|v| !v.is_finite())
                || *carrier_hz <= 0.
                || *modulation_hz <= 0.
                || *delay_s < 0. =>
            {
                Err(SimError::invalid(
                    "invalid amplitude-modulated source parameters",
                ))
            }
            Self::Constant { value } if !value.is_finite() => {
                Err(SimError::invalid("nonfinite constant source"))
            }
            Self::Sine {
                offset,
                amplitude,
                frequency_hz,
                phase_rad,
            } if !offset.is_finite()
                || !amplitude.is_finite()
                || !frequency_hz.is_finite()
                || *frequency_hz <= 0.
                || !phase_rad.is_finite() =>
            {
                Err(SimError::invalid("invalid sine parameters"))
            }
            Self::DampedSine {
                offset,
                amplitude,
                frequency_hz,
                delay_s,
                damping_per_s,
                phase_rad,
            } if !offset.is_finite()
                || !amplitude.is_finite()
                || !frequency_hz.is_finite()
                || *frequency_hz <= 0.
                || !delay_s.is_finite()
                || *delay_s < 0.
                || !damping_per_s.is_finite()
                || *damping_per_s < 0.
                || !phase_rad.is_finite() =>
            {
                Err(SimError::invalid("invalid damped sine parameters"))
            }
            Self::Pwl { points }
                if points.is_empty()
                    || points.len() > 4096
                    || points.iter().any(|p| {
                        !p.time_s.is_finite() || p.time_s < 0. || !p.value.is_finite()
                    })
                    || points.windows(2).any(|w| w[1].time_s <= w[0].time_s) =>
            {
                Err(SimError::invalid("invalid PWL points/order/budget"))
            }
            Self::Pulse {
                low,
                high,
                delay_s,
                rise_s,
                fall_s,
                width_s,
                period_s,
            } if !low.is_finite()
                || !high.is_finite()
                || !delay_s.is_finite()
                || *delay_s < 0.
                || !rise_s.is_finite()
                || *rise_s < 0.
                || !fall_s.is_finite()
                || *fall_s < 0.
                || !width_s.is_finite()
                || *width_s < 0.
                || !period_s.is_finite()
                || *period_s <= 0.
                || rise_s + width_s + fall_s > *period_s =>
            {
                Err(SimError::invalid("invalid pulse parameters"))
            }
            Self::Exponential {
                initial,
                pulsed,
                rise_delay_s,
                rise_tau_s,
                fall_delay_s,
                fall_tau_s,
            } if !initial.is_finite()
                || !pulsed.is_finite()
                || !rise_delay_s.is_finite()
                || *rise_delay_s < 0.
                || !rise_tau_s.is_finite()
                || *rise_tau_s <= 0.
                || !fall_delay_s.is_finite()
                || *fall_delay_s < *rise_delay_s
                || !fall_tau_s.is_finite()
                || *fall_tau_s <= 0. =>
            {
                Err(SimError::invalid("invalid exponential source parameters"))
            }
            _ => Ok(()),
        }
    }
    pub fn at(&self, time: f64) -> SimResult<f64> {
        self.validate()?;
        self.at_validated(time)
    }
    /// BoundSources validates and freezes definitions once before repeated evaluation.
    pub(crate) fn at_validated(&self, time: f64) -> SimResult<f64> {
        if !time.is_finite() || time < 0. {
            return Err(SimError::invalid("invalid source time"));
        }
        let value = match self {
            Self::TimeExpression { expression } => expression.evaluate(time)?.0,
            Self::FrequencyModulated {
                offset,
                amplitude,
                carrier_hz,
                modulation_index,
                modulation_hz,
                delay_s,
                modulation_phase_rad,
                carrier_phase_rad,
            } => {
                if time <= *delay_s {
                    0.
                } else {
                    let elapsed = time - delay_s;
                    let carrier = std::f64::consts::TAU * carrier_hz * elapsed + carrier_phase_rad;
                    let modulation =
                        std::f64::consts::TAU * modulation_hz * elapsed + modulation_phase_rad;
                    if !carrier.is_finite() || !modulation.is_finite() {
                        return Err(SimError::invalid("modulated source phase overflow"));
                    }
                    offset + amplitude * (carrier + modulation_index * modulation.sin()).sin()
                }
            }
            Self::AmplitudeModulated {
                offset,
                modulation_offset,
                modulation_amplitude,
                carrier_hz,
                modulation_hz,
                delay_s,
                modulation_phase_rad,
                carrier_phase_rad,
            } => {
                if time <= *delay_s {
                    0.
                } else {
                    let elapsed = time - delay_s;
                    let carrier = std::f64::consts::TAU * carrier_hz * elapsed + carrier_phase_rad;
                    let modulation =
                        std::f64::consts::TAU * modulation_hz * elapsed + modulation_phase_rad;
                    if !carrier.is_finite() || !modulation.is_finite() {
                        return Err(SimError::invalid("modulated source phase overflow"));
                    }
                    offset
                        + (modulation_offset + modulation_amplitude * modulation.sin())
                            * carrier.sin()
                }
            }
            Self::Constant { value } => *value,
            Self::Sine {
                offset,
                amplitude,
                frequency_hz,
                phase_rad,
            } => {
                let phase = std::f64::consts::TAU * frequency_hz * time + phase_rad;
                if !phase.is_finite() {
                    return Err(SimError::invalid("sine phase overflow"));
                }
                offset + amplitude * phase.sin()
            }
            Self::DampedSine {
                offset,
                amplitude,
                frequency_hz,
                delay_s,
                damping_per_s,
                phase_rad,
            } => {
                if time < *delay_s {
                    // ngspice SIN holds the phase-biased value before delay, so
                    // DC and transient time-zero excitation remain continuous.
                    offset + amplitude * phase_rad.sin()
                } else {
                    let elapsed = time - delay_s;
                    let phase = std::f64::consts::TAU * frequency_hz * elapsed + phase_rad;
                    if !phase.is_finite() {
                        return Err(SimError::invalid("damped sine phase overflow"));
                    }
                    offset + amplitude * (-damping_per_s * elapsed).exp() * phase.sin()
                }
            }
            Self::Pulse {
                low,
                high,
                delay_s,
                rise_s,
                fall_s,
                width_s,
                period_s,
            } => {
                if time < *delay_s {
                    *low
                } else {
                    let phase = (time - delay_s).rem_euclid(*period_s);
                    if phase < *rise_s && *rise_s > 0. {
                        low + (high - low) * phase / rise_s
                    } else if phase < rise_s + width_s {
                        *high
                    } else if phase < rise_s + width_s + fall_s && *fall_s > 0. {
                        high + (low - high) * (phase - rise_s - width_s) / fall_s
                    } else {
                        *low
                    }
                }
            }
            Self::Exponential {
                initial,
                pulsed,
                rise_delay_s,
                rise_tau_s,
                fall_delay_s,
                fall_tau_s,
            } => {
                let rise = if time < *rise_delay_s {
                    0.
                } else {
                    1. - (-(time - rise_delay_s) / rise_tau_s).exp()
                };
                let fall = if time < *fall_delay_s {
                    0.
                } else {
                    1. - (-(time - fall_delay_s) / fall_tau_s).exp()
                };
                initial + (pulsed - initial) * (rise - fall)
            }
            Self::Pwl { points } => {
                let index = points.partition_point(|p| p.time_s <= time);
                if index == 0 {
                    points[0].value
                } else if index == points.len() {
                    points[index - 1].value
                } else {
                    let a = &points[index - 1];
                    let b = &points[index];
                    let f = (time - a.time_s) / (b.time_s - a.time_s);
                    (1. - f) * a.value + f * b.value
                }
            }
        };
        crate::quantity::finite(value, "source evaluation")
    }
    pub fn breakpoints(&self) -> Vec<f64> {
        match self {
            Self::Pwl { points } => points.iter().map(|p| p.time_s).collect(),
            Self::Exponential {
                rise_delay_s,
                fall_delay_s,
                ..
            } => {
                vec![*rise_delay_s, *fall_delay_s]
            }
            Self::DampedSine { delay_s, .. }
            | Self::FrequencyModulated { delay_s, .. }
            | Self::AmplitudeModulated { delay_s, .. } => vec![*delay_s],
            _ => Vec::new(),
        }
    }

    /// Next PULSE corner in a finite open/closed interval. Periodic corners
    /// cannot be stored in the finite static breakpoint list. Inspect only
    /// the current and following cycle, keeping work and allocation bounded.
    /// A corner equal to `after` belongs to committed history, not a zero step.
    pub(crate) fn next_periodic_breakpoint(&self, after: f64, until: f64) -> Option<f64> {
        let Self::Pulse{delay_s,rise_s,width_s,fall_s,period_s,..}=self else{return None};
        let cycle = ((after-delay_s)/period_s).floor().max(0.);
        let mut next: Option<f64> = None;
        for index in [cycle,cycle+1.] {
            let base = delay_s+index*period_s;
            for offset in [0.,*rise_s,rise_s+width_s,rise_s+width_s+fall_s] {
                // The following cycle's zero offset already represents this
                // boundary. Reassociating base+period can differ by one ULP.
                if offset == *period_s { continue; }
                let corner = base+offset;
                if corner.is_finite() && corner>after && corner<=until && next.is_none_or(|n|corner<n) {
                    next=Some(corner);
                }
            }
        }
        next
    }
}
