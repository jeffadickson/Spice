use crate::{
    api::Manifest,
    assertion::Outcome,
    error::{SimError, SimResult},
    measurement::value_at,
    transient::Sample,
};
use serde::{Deserialize, Serialize};
use std::collections::BTreeSet;
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(tag = "kind", rename_all = "snake_case", deny_unknown_fields)]
pub enum Operation {
    ValueAt { time_s: f64 },
    Minimum { start_s: f64, stop_s: f64 },
    Maximum { start_s: f64, stop_s: f64 },
    Integral { start_s: f64, stop_s: f64 },
    Rms { start_s: f64, stop_s: f64 },
}
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct MeasurementSpec {
    pub id: String,
    pub signal: String,
    pub operation: Operation,
}
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct AssertionSpec {
    pub id: String,
    pub measurement: String,
    pub unit: String,
    pub low: f64,
    pub high: f64,
}
/// A requested physical observation, independent of measurement operations.
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(tag = "kind", rename_all = "snake_case", deny_unknown_fields)]
pub enum ObservableSpec {
    /// Sum dQ/d(P-N) for qualified same-oriented parallel junction terms.
    JunctionCapacitance { id: String, elements: Vec<String> },
}
#[derive(Debug, Clone, Default, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct ExperimentSpec {
    /// Explicit model observations; absent preserves legacy output shape.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub observables: Vec<ObservableSpec>,
    #[serde(default)]
    pub measurements: Vec<MeasurementSpec>,
    #[serde(default)]
    pub assertions: Vec<AssertionSpec>,
}
#[derive(Debug, Serialize)]
pub struct MeasurementResult {
    pub id: String,
    pub signal: String,
    pub unit: String,
    pub status: &'static str,
    pub value: Option<f64>,
    pub reason: Option<String>,
}
#[derive(Debug, Serialize)]
pub struct AssertionResult {
    pub id: String,
    pub measurement: String,
    pub outcome: Outcome,
    pub reason: Option<String>,
}
impl ExperimentSpec {
    pub fn validate(&self) -> SimResult<()> {
        if self.measurements.len() > 256 || self.assertions.len() > 512 || self.observables.len() > 128 {
            return Err(SimError::invalid("experiment size limit"));
        }
        let mut observable_ids = BTreeSet::new();
        for ObservableSpec::JunctionCapacitance { id, elements } in &self.observables {
            if id.is_empty() || id.len()>256 || !observable_ids.insert(id)
                || elements.is_empty() || elements.len()>16
                || elements.iter().any(|e| e.is_empty() || e.len()>256)
                || elements.iter().collect::<BTreeSet<_>>().len()!=elements.len() {
                return Err(SimError::invalid("invalid/duplicate junction observation"));
            }
        }
        let mut ids = BTreeSet::new();
        for m in &self.measurements {
            if m.id.is_empty() || m.id.len() > 256 || m.signal.len() > 512 || !ids.insert(&m.id) {
                return Err(SimError::invalid("invalid/duplicate measurement ID"));
            }
            match m.operation {
                Operation::ValueAt { time_s } if !time_s.is_finite() || time_s < 0. => {
                    return Err(SimError::invalid("invalid measurement time"));
                }
                Operation::Minimum { start_s, stop_s }
                | Operation::Maximum { start_s, stop_s }
                | Operation::Integral { start_s, stop_s }
                | Operation::Rms { start_s, stop_s }
                    if !start_s.is_finite()
                        || !stop_s.is_finite()
                        || start_s < 0.
                        || stop_s <= start_s =>
                {
                    return Err(SimError::invalid("invalid measurement window"));
                }
                _ => {}
            }
        }
        let mut assertions = BTreeSet::new();
        for a in &self.assertions {
            if a.id.is_empty()
                || a.id.len() > 256
                || a.unit.len() > 64
                || !assertions.insert(&a.id)
                || !ids.contains(&a.measurement)
                || !a.low.is_finite()
                || !a.high.is_finite()
                || a.low > a.high
            {
                return Err(SimError::invalid("invalid assertion bounds/reference/ID"));
            }
        }
        Ok(())
    }
}
fn calculate(samples: &[Sample], signal: usize, operation: &Operation) -> SimResult<f64> {
    let (start, stop) = match *operation {
        Operation::ValueAt { time_s } => return value_at(samples, signal, time_s),
        Operation::Minimum { start_s, stop_s }
        | Operation::Maximum { start_s, stop_s }
        | Operation::Integral { start_s, stop_s }
        | Operation::Rms { start_s, stop_s } => (start_s, stop_s),
    };
    let mut points = vec![(start, value_at(samples, signal, start)?)];
    points.extend(
        samples
            .iter()
            .filter(|s| s.time_s > start && s.time_s < stop)
            .map(|s| (s.time_s, s.values[signal])),
    );
    points.push((stop, value_at(samples, signal, stop)?));
    let value = match operation {
        Operation::Minimum { .. } => points.iter().map(|p| p.1).fold(f64::INFINITY, f64::min),
        Operation::Maximum { .. } => points.iter().map(|p| p.1).fold(f64::NEG_INFINITY, f64::max),
        Operation::Integral { .. } => points
            .windows(2)
            .map(|w| (w[1].0 - w[0].0) * (w[0].1 / 2. + w[1].1 / 2.))
            .sum(),
        Operation::Rms { .. } => rms_piecewise_linear(&points, stop - start)?,
        Operation::ValueAt { .. } => unreachable!(),
    };
    crate::quantity::finite(value, "measurement")
}
pub fn evaluate(
    manifest: &Manifest,
    spec: &ExperimentSpec,
) -> SimResult<(Vec<MeasurementResult>, Vec<AssertionResult>)> {
    spec.validate()?;
    let mut measurements = Vec::new();
    for m in &spec.measurements {
        let index = manifest.signals.iter().position(|s| s.id == m.signal);
        let unit = index.map(|i| manifest.signals[i].unit).unwrap_or("");
        let unit = if matches!(m.operation, Operation::Integral { .. }) {
            format!("{unit}*s")
        } else {
            unit.to_string()
        };
        let value = match index {
            Some(i) => calculate(&manifest.samples, i, &m.operation),
            None => Err(SimError::invalid("signal not recorded/available")),
        };
        let (value, reason) = match value {
            Ok(v) => (Some(v), None),
            Err(e) => (None, Some(e.message)),
        };
        measurements.push(MeasurementResult {
            id: m.id.clone(),
            signal: m.signal.clone(),
            unit,
            status: if value.is_some() {
                "valid"
            } else {
                "unavailable"
            },
            value,
            reason,
        });
    }
    let assertions = spec
        .assertions
        .iter()
        .map(|a| {
            let m = measurements
                .iter()
                .find(|m| m.id == a.measurement)
                .expect("validated measurement reference");
            let mismatch = m.unit != a.unit;
            AssertionResult {
                id: a.id.clone(),
                measurement: a.measurement.clone(),
                outcome: crate::assertion::within(
                    if mismatch { None } else { m.value },
                    a.low,
                    a.high,
                ),
                reason: if mismatch {
                    Some("assertion unit mismatch".into())
                } else {
                    m.reason.clone()
                },
            }
        })
        .collect();
    Ok((measurements, assertions))
}

/// RMS of the recorded piecewise-linear interpolant, in the original signal
/// unit. Normalize amplitudes before forming norms so finite large/tiny values
/// are not lost by squaring physical samples. This does not change the waveform.
fn rms_piecewise_linear(points: &[(f64, f64)], duration: f64) -> SimResult<f64> {
    if points.len() < 2 || !duration.is_finite() || duration <= 0.
        || points.iter().any(|(time, value)| !time.is_finite() || !value.is_finite()) {
        return Err(SimError::invalid("invalid RMS data or duration"));
    }
    let scale = points.iter().map(|(_, value)| value.abs()).fold(0., f64::max);
    let constant = points.iter().all(|(_, value)| *value == points[0].1);
    let root_duration = duration.sqrt();
    let root_three = 3_f64.sqrt();
    let mut norm = 0_f64;
    for pair in points.windows(2) {
        let width = pair[1].0 - pair[0].0;
        if !width.is_finite() || width < 0. {
            return Err(SimError::invalid("invalid RMS segment ordering"));
        }
        // A duplicate endpoint contributes no time or energy. Skip it before
        // arithmetic; zero times an overflowing intermediate is not zero.
        if width == 0. || constant { continue; }
        let a = pair[0].1 / scale;
        let b = pair[1].1 / scale;
        // Average square on a linear segment is midpoint^2 + half_difference^2/3.
        // Standard-library hypot avoids explicitly squaring either contribution.
        let segment = a.midpoint(b).hypot(a.midpoint(-b) / root_three);
        // Square roots before division avoid underflow of width/duration itself.
        let weighted = segment * (width.sqrt() / root_duration);
        norm = norm.hypot(weighted);
    }
    // Preserve an exactly recorded constant level, including subnormals, rather
    // than introduce roundoff through otherwise unnecessary time weighting.
    // Ordering was still checked for every segment before taking this result.
    if constant { return Ok(scale); }
    if !norm.is_finite() { return Err(SimError::invalid("nonfinite RMS norm")); }
    // A linear interpolant and its RMS cannot exceed the largest absolute
    // endpoint. Preserve this convex bound against accumulated roundoff only.
    crate::quantity::finite(scale * norm.min(1.), "RMS measurement")
}
