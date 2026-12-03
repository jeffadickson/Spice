//! Output-only grounded-RC algebraic reconstruction. Integration is completed
//! before this module runs; query times never become accepted history or LTE work.
use crate::{
    api::{Analysis, Request},
    audit::{AuditOptions, AuditReport, Check},
    circuit::{Circuit, Element},
    compile::{CompiledCircuit, compile},
    configured::TransientConfig,
    dc::solve_csc_verified,
    error::{ErrorCode, SimError, SimResult},
    ids::NodeId,
    linalg::LinearSolver,
    sources::BoundSources,
    transient::Sample,
};
use serde::Serialize;
use sha2::{Digest, Sha256};
use std::collections::BTreeSet;
/// Versioned provenance and separate provider-call accounting for output queries.
#[derive(Debug, Serialize)]
pub struct ObservationInfo {
    pub profile: &'static str,
    pub audit_scope: &'static str,
    pub storage_interpolation: &'static str,
    pub backend_id: &'static str,
    pub storage_nodes: Vec<String>,
    pub query_count: usize,
    pub endpoint_reuses: usize,
    pub reconstructed_samples: usize,
    pub linear_solves: usize,
    pub physical_request_sha256: String,
    pub query_times_sha256: String,
    pub accepted_public_trajectory_sha256: String,
    pub accepted_full_trajectory_sha256: String,
}
/// Query states share the original signal columns; temporary injections stay internal.
/// Consistency checks concern only the algebraic observation network, not dQ/dt.
#[derive(Debug, Serialize)]
pub struct ObservationResult {
    pub samples: Vec<Sample>,
    pub info: ObservationInfo,
    pub consistency: AuditReport,
}
fn unsupported(message: &str) -> SimError {
    SimError::new(ErrorCode::Unsupported, message)
}
/// A public, interoperable hash of binary64 times: domain+NUL, u64 count,
/// then each IEEE754 bit pattern, all integers little endian. Domain is versioned.
pub fn times_hash(times: &[f64]) -> String {
    let mut hash = Sha256::new();
    hash.update(b"spice-observation-times-v1\0");
    hash.update((times.len() as u64).to_le_bytes());
    for time in times {
        hash.update(time.to_bits().to_le_bytes());
    }
    format!("{:x}", hash.finalize())
}
/// Same binary rule with domain spice-accepted-trajectory-v1, then sample count,
/// and time bits/value-count/value bits per row. No decimal serialization occurs.
pub fn trajectory_hash(samples: &[Sample]) -> String {
    trajectory_hash_refs(&samples.iter().collect::<Vec<_>>())
}
fn trajectory_hash_refs(samples: &[&Sample]) -> String {
    let mut hash = Sha256::new();
    hash.update(b"spice-accepted-trajectory-v1\0");
    hash.update((samples.len() as u64).to_le_bytes());
    for sample in samples {
        hash.update(sample.time_s.to_bits().to_le_bytes());
        hash.update((sample.values.len() as u64).to_le_bytes());
        for value in &sample.values {
            hash.update(value.to_bits().to_le_bytes());
        }
    }
    format!("{:x}", hash.finalize())
}
pub(crate) fn validate(
    circuit: &Circuit,
    options: &TransientConfig,
    experiment: bool,
) -> SimResult<Vec<NodeId>> {
    let times = options
        .observation_times_s
        .as_ref()
        .ok_or_else(|| SimError::invalid("missing output query vector"))?;
    if times.is_empty() || times.len() > 100_000 {
        return Err(SimError::new(
            ErrorCode::ResourceExhausted,
            "output observation query count outside1..100000",
        ));
    }
    if times
        .iter()
        .any(|t| !t.is_finite() || *t < 0. || *t > options.stop_s)
        || times.windows(2).any(|p| p[1] <= p[0])
    {
        return Err(SimError::invalid("invalid output observation times"));
    }
    if experiment
        || options.initial_state.is_some()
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
        return Err(unsupported(
            "output observations require OP linear R/C and independent V/I without experiments",
        ));
    }
    circuit.validate()?;
    let mut nodes = BTreeSet::new();
    for element in &circuit.elements {
        if let Element::Capacitor { p, n, .. } = element {
            if (p.0 == 0) == (n.0 == 0) {
                return Err(unsupported("output observations require grounded storage"));
            }
            nodes.insert(if p.0 == 0 { *n } else { *p });
        }
    }
    if nodes.is_empty() {
        return Err(unsupported(
            "output observations require grounded capacitor storage",
        ));
    }
    if circuit
        .elements
        .iter()
        .any(|e| matches!(e,Element::Voltage{p,n,..}if nodes.contains(p)||nodes.contains(n)))
    {
        return Err(unsupported(
            "output storage node must not touch an ideal voltage source",
        ));
    }
    Ok(nodes.into_iter().collect())
}
struct Algebraic {
    plan: CompiledCircuit,
    sources: BoundSources,
    clamps: Vec<(NodeId, String, usize)>,
}
fn algebraic(
    original: &CompiledCircuit,
    nodes: &[NodeId],
    options: &TransientConfig,
    solver: &dyn LinearSolver,
) -> SimResult<Algebraic> {
    let dimension = original
        .unknown_count()
        .checked_add(nodes.len())
        .ok_or_else(|| {
            SimError::new(
                ErrorCode::ResourceExhausted,
                "output algebraic dimension overflow",
            )
        })?;
    if dimension > solver.capabilities().max_unknowns {
        return Err(SimError::new(
            ErrorCode::ResourceExhausted,
            "selected backend cannot admit extra output-constraint unknowns",
        ));
    }
    let mut circuit = original.circuit.clone();
    circuit
        .elements
        .retain(|e| !matches!(e, Element::Capacitor { .. }));
    let mut names = original
        .circuit
        .elements
        .iter()
        .map(|e| e.id().to_ascii_lowercase())
        .collect::<BTreeSet<_>>();
    let mut next = 0;
    let mut clamps = Vec::new();
    for &node in nodes {
        let id = loop {
            let id = format!("__observation_storage_{next}");
            next += 1;
            if names.insert(id.to_ascii_lowercase()) {
                break id;
            }
        };
        circuit.elements.push(Element::Voltage {
            id: id.clone(),
            p: node,
            n: NodeId(0),
            volts: 0.,
        });
        clamps.push((node, id));
    }
    let plan = compile(&circuit)?;
    let sources = BoundSources::new(&plan, &options.sources)?;
    let clamps = clamps
        .into_iter()
        .map(|(node, id)| {
            let row = plan
                .branch_index(&id)
                .ok_or_else(|| SimError::invalid("missing output storage constraint"))?;
            Ok((node, id, row))
        })
        .collect::<SimResult<Vec<_>>>()?;
    Ok(Algebraic {
        plan,
        sources,
        clamps,
    })
}
fn full_trajectory<'a>(
    samples: &'a [Sample],
    midpoints: &'a [Option<Sample>],
    dimension: usize,
) -> SimResult<Vec<&'a Sample>> {
    if samples.is_empty() || !midpoints.is_empty() && midpoints.len() + 1 != samples.len() {
        return Err(SimError::invalid("incomplete accepted observation history"));
    }
    let mut full = Vec::new();
    for (index, sample) in samples.iter().enumerate() {
        if let Some(mid) = index
            .checked_sub(1)
            .and_then(|i| midpoints.get(i))
            .and_then(Option::as_ref)
        {
            full.push(mid);
        }
        full.push(sample);
    }
    if full.iter().any(|s| {
        !s.time_s.is_finite()
            || s.values.len() != dimension
            || s.values.iter().any(|v| !v.is_finite())
    }) || full.windows(2).any(|p| p[1].time_s <= p[0].time_s)
    {
        return Err(SimError::invalid("invalid accepted observation trajectory"));
    }
    Ok(full)
}
pub(crate) fn evaluate(
    request: &Request,
    original: &CompiledCircuit,
    options: &TransientConfig,
    solver: &dyn LinearSolver,
    samples: &[Sample],
    midpoints: &[Option<Sample>],
) -> SimResult<ObservationResult> {
    let nodes = validate(&request.circuit, options, request.experiment.is_some())?;
    let times = options.observation_times_s.as_ref().unwrap();
    let full = full_trajectory(samples, midpoints, original.unknown_count())?;
    if full
        .len()
        .checked_add(times.len())
        .and_then(|n| n.checked_mul(original.unknown_count()))
        .is_none_or(|n| n > 2_000_000)
    {
        return Err(SimError::new(
            ErrorCode::ResourceExhausted,
            "accepted plus observation recording budget exceeded",
        ));
    }
    let counter = crate::newton::CorrectionCounter {
        inner: solver,
        calls: std::sync::atomic::AtomicUsize::new(0),
    };
    let mut network = None;
    let mut output = Vec::with_capacity(times.len());
    let mut reused = 0;
    let mut consistency = AuditReport { checks: Vec::new() };
    for &time in times {
        match full.binary_search_by(|s| s.time_s.partial_cmp(&time).unwrap()) {
            Ok(index) => {
                output.push(Sample {
                    time_s: time,
                    values: full[index].values.clone(),
                });
                reused += 1;
            }
            Err(index) => {
                if index == 0 || index == full.len() {
                    return Err(SimError::invalid("output observations cannot extrapolate"));
                }
                if network.is_none() {
                    network = Some(algebraic(original, &nodes, options, solver)?);
                }
                let network = network.as_ref().unwrap();
                let before = full[index - 1];
                let after = full[index];
                let fraction = (time - before.time_s) / (after.time_s - before.time_s);
                if !fraction.is_finite() || fraction <= 0. || fraction >= 1. {
                    return Err(SimError::invalid("output interpolation fraction invalid"));
                }
                let mut rhs = network.sources.rhs(time)?;
                let mut effective = network.plan.circuit.clone();
                for source in &options.sources {
                    let value = source.waveform.at(time)?;
                    match effective.elements.iter_mut().find(|e| e.id() == source.id) {
                        Some(Element::Voltage { volts, .. }) => *volts = value,
                        Some(Element::Current { amps, .. }) => *amps = value,
                        _ => return Err(SimError::invalid("missing output source identity")),
                    }
                }
                for (node, id, row) in &network.clamps {
                    let i = node
                        .unknown()
                        .ok_or_else(|| SimError::invalid("ground cannot be storage"))?;
                    let value = (1. - fraction) * before.values[i] + fraction * after.values[i];
                    if !value.is_finite() {
                        return Err(SimError::new(
                            ErrorCode::NumericalFailure,
                            "nonfinite interpolated storage voltage",
                        ));
                    }
                    rhs[*row] = value;
                    match effective.elements.iter_mut().find(|e| e.id() == id) {
                        Some(Element::Voltage { volts, .. }) => *volts = value,
                        _ => return Err(SimError::invalid("missing internal output constraint")),
                    }
                }
                let (values, _) =
                    solve_csc_verified(network.plan.conductance_sparse(), &rhs, &counter)?;
                let mut checks =
                    crate::audit::dc(&effective, &values, AuditOptions::default(), None)?;
                for check in &mut checks.checks {
                    check.id = format!("observation_algebraic:{}", check.id);
                    check.reason = Some(format!(
                        "algebraic observation consistency; query_time_s={time}"
                    ));
                }
                if checks.has_failures() {
                    return Err(SimError::new(
                        ErrorCode::NumericalFailure,
                        "algebraic observation consistency failed",
                    ));
                }
                consistency.merge_worst(checks);
                let mut projected = values[..original.circuit.nodes.len() - 1].to_vec();
                for id in &original.branch_ids {
                    let row = network.plan.branch_index(id).ok_or_else(|| {
                        SimError::invalid("original source current identity lost")
                    })?;
                    projected.push(values[row]);
                }
                if projected.len() != original.unknown_count() {
                    return Err(SimError::invalid("observation projection shape mismatch"));
                }
                output.push(Sample {
                    time_s: time,
                    values: projected,
                });
            }
        }
    }
    consistency.checks.push(Check::not_checked("observation_storage_derivative","A","algebraic output consistency does not verify capacitor dQ/dt at interpolated query times; internal constraint currents are net injections only"));
    consistency.checks.push(Check::not_checked(
        "observation_storage_energy",
        "J",
        "output-only storage-voltage interpolation is not a continuous energy proof",
    ));
    let mut physical = request.clone();
    if let Analysis::TransientConfigured { options } = &mut physical.analysis {
        options.observation_times_s = None;
    }
    Ok(ObservationResult {
        info: ObservationInfo {
            profile: "grounded_rc_algebraic_v1",
            audit_scope: "algebraic_observation_consistency",
            storage_interpolation: "piecewise_linear_accepted_storage_voltage",
            backend_id: solver.capabilities().id,
            storage_nodes: nodes
                .iter()
                .map(|n| original.circuit.nodes[n.0].clone())
                .collect(),
            query_count: times.len(),
            endpoint_reuses: reused,
            reconstructed_samples: times.len() - reused,
            linear_solves: counter.calls.load(std::sync::atomic::Ordering::Relaxed),
            physical_request_sha256: crate::provenance::request_hash(&physical)?,
            query_times_sha256: times_hash(times),
            accepted_public_trajectory_sha256: trajectory_hash(samples),
            accepted_full_trajectory_sha256: trajectory_hash_refs(&full),
        },
        samples: output,
        consistency,
    })
}
#[cfg(test)]
mod tests {
    use super::*;
    use crate::{
        backend::DenseLu,
        linalg::{BackendCapabilities, Matrix},
    };
    struct Refusing {
        small: bool,
    }
    impl LinearSolver for Refusing {
        fn name(&self) -> &'static str {
            "observation-test"
        }
        fn capabilities(&self) -> BackendCapabilities {
            let mut c = DenseLu.capabilities();
            c.id = self.name();
            if self.small {
                c.max_unknowns = 3;
            }
            c
        }
        fn solve(&self, _: &Matrix, _: &[f64]) -> SimResult<Vec<f64>> {
            Err(SimError::new(
                ErrorCode::NumericalFailure,
                "deliberate output provider failure",
            ))
        }
    }
    fn fixture() -> (Request, CompiledCircuit, TransientConfig, Vec<Sample>) {
        let request:Request=serde_json::from_value(serde_json::json!({"schema_version":"1","case_id":"observation-provider","circuit":{"nodes":["0","in","out"],"elements":[{"kind":"voltage","id":"V1","p":1,"n":0,"volts":2.},{"kind":"resistor","id":"R1","p":1,"n":2,"ohms":1.},{"kind":"capacitor","id":"C1","p":2,"n":0,"farads":1.}]},"analysis":{"kind":"transient_configured","options":{"stop_s":1.,"max_step_s":0.1,"max_steps":100,"observation_times_s":[0.5]}}})).unwrap();
        let Analysis::TransientConfigured { options } = &request.analysis else {
            unreachable!()
        };
        let plan = compile(&request.circuit).unwrap();
        let samples = vec![
            Sample {
                time_s: 0.,
                values: vec![2., 2., 0.],
            },
            Sample {
                time_s: 1.,
                values: vec![2., 2., 0.],
            },
        ];
        let options = options.clone();
        (request, plan, options, samples)
    }
    #[test]
    fn extra_unknowns_are_preflighted_against_the_same_provider() {
        let (r, p, o, s) = fixture();
        let failure = evaluate(&r, &p, &o, &Refusing { small: true }, &s, &[]).unwrap_err();
        assert_eq!(failure.code, ErrorCode::ResourceExhausted);
        assert!(failure.message.contains("extra output-constraint"));
    }
    #[test]
    fn failed_query_provider_preserves_accepted_history_and_publishes_nothing() {
        let (r, p, o, s) = fixture();
        let hash = trajectory_hash(&s);
        let failure = evaluate(&r, &p, &o, &Refusing { small: false }, &s, &[]).unwrap_err();
        assert_eq!(failure.code, ErrorCode::NumericalFailure);
        assert!(failure.message.contains("deliberate output provider"));
        assert_eq!(hash, trajectory_hash(&s));
    }
}
