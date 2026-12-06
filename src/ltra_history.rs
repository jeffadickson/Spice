//! Pure native trials and Rust-owned accepted line histories. Global solves remain
//! on the selected provider; only the two local constitutive currents are reduced.
use crate::{
    audit::{AuditOptions, Check},
    circuit::Element,
    compile::CompiledCircuit,
    configured::Method,
    error::{ErrorCode, SimError, SimResult},
    ids::NodeId,
    sparse::SparseAccumulator,
};
use spice_ltra_host::{Model, Parameters, Sample, Trial};

fn native_error(error: spice_ltra_host::Error) -> SimError {
    let code = match error.kind() {
        spice_ltra_host::ErrorKind::Provider | spice_ltra_host::ErrorKind::Abi => {
            ErrorCode::Unsupported
        }
        spice_ltra_host::ErrorKind::History | spice_ltra_host::ErrorKind::Model => {
            ErrorCode::InvalidInput
        }
        _ => ErrorCode::NumericalFailure,
    };
    SimError::new(code, error.to_string())
}
fn voltage(values: &[f64], node: NodeId) -> f64 {
    node.unknown().map_or(0., |i| values[i])
}
/// Conservative first arrivals: every known source corner is shifted by each
/// physical line delay, including lines behind nonlinear networks. This does
/// not infer arbitrary cascaded paths or repeated reflection events.
fn delayed_source_event(
    sources: &crate::sources::BoundSources,
    delays: &[f64],
    after: f64,
    until: f64,
) -> SimResult<Option<f64>> {
    if !after.is_finite()
        || !until.is_finite()
        || after < 0.
        || until < after
        || delays.iter().any(|d| !d.is_finite() || *d <= 0.)
    {
        return Err(SimError::invalid("invalid delayed source event interval"));
    }
    let mut earliest: Option<f64> = None;
    for &delay in delays {
        // Widen the inverse translation by one ULP, then validate the actual
        // forward-rounded arrival. A committed rounded corner cannot recur.
        let mut cursor = (after - delay).next_down();
        let limit = (until - delay).next_up();
        for attempt in 0..32 {
            let Some(corner) = sources.next_breakpoint(cursor, limit) else {
                break;
            };
            let arrival = corner + delay;
            if arrival > after && arrival <= until {
                earliest = Some(earliest.map_or(arrival, |old| old.min(arrival)));
                break;
            }
            if arrival > until {
                break;
            }
            if corner <= cursor || attempt == 31 {
                return Err(SimError::new(
                    ErrorCode::ResourceExhausted,
                    "delayed source events exceed time resolution",
                ));
            }
            cursor = corner;
        }
    }
    Ok(earliest)
}
/// One private replay copy; accepted trials borrow their immutable samples.
fn replay_prefix(samples:&[Sample],extra:Option<Sample>)->Vec<Sample> {
    // Reserve the charged final size before copying. Clone followed by push
    // can grow to at least four (or twice n) despite the n+1 scratch charge.
    let mut records=Vec::with_capacity(samples.len()+usize::from(extra.is_some()));
    records.extend_from_slice(samples);
    if let Some(sample)=extra{records.push(sample);}
    records
}
#[cfg(test)]
mod replay_buffer_contracts {
    use super::*;
    #[test]
    fn private_replay_capacity_stays_within_the_charged_one_extra_sample() {
        for count in [1,2,3,32,1000] {
            let samples:Vec<_>=(0..count).map(|i|Sample{time:i as f64,values:[-0.;6]}).collect();
            let extra=Sample{time:count as f64+0.5,values:[1_f64.next_up();6]};
            let replay=replay_prefix(&samples,Some(extra));
            assert_eq!(replay.len(),count+1);
            assert!(replay.capacity()<=count+1,"allocated{} samples, charged{}",replay.capacity(),count+1);
            for (original,copied) in samples.iter().chain(std::iter::once(&extra)).zip(&replay) {
                assert_eq!(original.time.to_bits(),copied.time.to_bits());
                assert_eq!(original.values.map(f64::to_bits),copied.values.map(f64::to_bits));
            }
            let accepted=replay_prefix(&samples,None);
            assert_eq!(accepted.len(),count);assert!(accepted.capacity()<=count+1);
        }
    }
}
struct Device {
    id: String,
    nodes: [NodeId; 4],
    model: Model,
    // Never share solver prefix slots or exact candidate memo entries with
    // audits. This independently created context sees accepted prefixes only.
    audit_model:Model,
    // Native ABI layout, published together with frames. Borrowing avoids an
    // O(prefix length) allocation/copy on every trial and independent audit.
    accepted_samples:Vec<Sample>,
    memo:AcceptedTrialMemo,
}

#[derive(Clone,Copy,PartialEq,Eq)]
enum TrialPrefix { Accepted, Private }

/// One exact candidate for the current immutable accepted-history revision.
/// Private adaptive midpoints must never read or replace this entry.
#[derive(Default)]
struct AcceptedTrialMemo {
    value:std::sync::Mutex<Option<(u64,Trial)>>,
}
impl AcceptedTrialMemo {
    fn evaluate(&self,time:f64,prefix:TrialPrefix,evaluate:impl FnOnce()->SimResult<Trial>)->SimResult<Trial> {
        if prefix==TrialPrefix::Accepted {
            let entry=self.value.lock().unwrap_or_else(std::sync::PoisonError::into_inner);
            if let Some((bits,raw))=*entry {
                if bits==time.to_bits(){
                    tracing::trace!(time_s=time,"line_exact_trial_memo_hit");
                    return Ok(raw);
                }
            }
        }
        // Never hold the memo lock over a native call. Duplicate concurrent
        // computations are safe; this is bounded reuse, not exactly-once work.
        match evaluate() {
            Ok(raw)=>{
                if prefix==TrialPrefix::Accepted {
                    *self.value.lock().unwrap_or_else(std::sync::PoisonError::into_inner)=Some((time.to_bits(),raw));
                }
                Ok(raw)
            }
            Err(error)=>{self.clear();Err(error)}
        }
    }
    fn clear(&self) {
        *self.value.lock().unwrap_or_else(std::sync::PoisonError::into_inner)=None;
    }
}

#[cfg(test)]
mod exact_trial_memo_contracts {
    use super::*;
    use std::cell::Cell;
    fn raw(v:f64)->Trial {Trial{matrix:[[v;6];6],rhs:[v;6],breakpoint:0.,delay:1.,maximum_step:1.}}
    #[test]
    fn exact_accepted_candidate_is_reused_but_a_different_time_is_not() {
        let memo=AcceptedTrialMemo::default();let calls=Cell::new(0);
        for time in [1_f64,1.,1_f64.next_up()] {
            memo.evaluate(time,TrialPrefix::Accepted,||{calls.set(calls.get()+1);Ok(raw(1.))}).unwrap();
        }
        assert_eq!(calls.get(),2);
    }
    #[test]
    fn private_prefixes_bypass_the_entry_and_failures_invalidate_it() {
        let memo=AcceptedTrialMemo::default();
        memo.evaluate(1.,TrialPrefix::Accepted,||Ok(raw(1.))).unwrap();
        assert_eq!(memo.evaluate(1.,TrialPrefix::Private,||Ok(raw(2.))).unwrap().rhs,[2.;6]);
        assert_eq!(memo.evaluate(1.,TrialPrefix::Accepted,||Ok(raw(3.))).unwrap().rhs,[1.;6]);
        assert!(memo.evaluate(2.,TrialPrefix::Private,||Err(SimError::invalid("rejected private trial"))).is_err());
        assert_eq!(memo.evaluate(1.,TrialPrefix::Accepted,||Ok(raw(4.))).unwrap().rhs,[4.;6]);
        memo.clear();
        assert_eq!(memo.evaluate(1.,TrialPrefix::Accepted,||Ok(raw(5.))).unwrap().rhs,[5.;6]);
    }
    #[test]
    #[ignore="requires trusted corrected Windows ABI3 SPICE_LTRA_HOST"]
    fn native_memo_revision_and_private_prefixes_match_stateless_full_history() {
        let circuit:crate::circuit::Circuit=serde_json::from_str(r#"{"nodes":["0","a","b"],"elements":[{"kind":"voltage","id":"va","p":1,"n":0,"volts":0},{"kind":"voltage","id":"vb","p":2,"n":0,"volts":0},{"kind":"ltra","id":"o","p":1,"n":0,"p2":2,"n2":0,"model":{"resistance":100,"inductance":1e-6,"capacitance":1e-9,"length":1}}]}"#).unwrap();
        let plan=crate::compile::compile(&circuit).unwrap();
        let mut owner=History::new(&plan,&vec![0.;plan.unknown_count()]).unwrap();
        // Audit a committed zero solution before any solver trial has populated
        // either solver native prefix slot. Audit reuse must populate only its
        // independently constructed context and leave solver slots empty.
        let mut audit_owner=History::new(&plan,&vec![0.;plan.unknown_count()]).unwrap();
        let audit_time=0.2*audit_owner.maximum_step();
        audit_owner.commit(None,Frame{time:audit_time,records:vec![[0.;6]]}).unwrap();
        assert_eq!(audit_owner.devices[0].model.allocation().unwrap().retained_samples,0);
        let checks=audit_owner.audit(audit_time,AuditOptions::default()).unwrap();
        assert_eq!(checks.len(),2);
        assert!(checks.iter().all(|check|check.status==crate::audit::CheckStatus::Passed));
        assert_eq!(audit_owner.devices[0].model.allocation().unwrap().retained_samples,0,
            "audits must not consult or populate solver native prefix caches");
        assert!(audit_owner.devices[0].audit_model.allocation().unwrap().retained_samples>0,
            "audit prefix reuse must belong to an independently created context");
        let candidate=0.8*owner.maximum_step();let earlier=0.4*owner.maximum_step();
        let initial=owner.trial(0,None,candidate).unwrap();
        assert!(owner.commit(None,Frame{time:0.,records:vec![[0.;6]]}).is_err());
        let bits=|trial:Trial|trial.matrix.into_iter().flatten().chain(trial.rhs)
            .chain([trial.breakpoint,trial.delay,trial.maximum_step]).map(f64::to_bits).collect::<Vec<_>>();
        assert_eq!(bits(owner.trial(0,None,candidate).unwrap()),bits(initial));
        owner.commit(None,Frame{time:earlier,records:vec![[0.;6]]}).unwrap();
        let accepted=owner.trial(0,None,candidate).unwrap();
        let reference=owner.devices[0].model.evaluate_reference(&owner.native_records(0,None),candidate).unwrap();
        assert_eq!(bits(accepted),bits(reference));
        assert_ne!(bits(accepted),bits(initial),"revision witness must change the numerical companion");
        let private=Frame{time:0.6*owner.maximum_step(),records:vec![[0.;6]]};
        let trial=owner.trial(0,Some(&private),candidate).unwrap();
        let reference=owner.devices[0].model.evaluate_reference(&owner.native_records(0,Some(&private)),candidate).unwrap();
        assert_eq!(bits(trial),bits(reference));
        assert_eq!(bits(owner.trial(0,None,candidate).unwrap()),bits(accepted));
        let invalid=Frame{time:private.time,records:vec![[f64::NAN;6]]};
        assert!(owner.trial(0,Some(&invalid),candidate).is_err());
        assert_eq!(bits(owner.trial(0,None,candidate).unwrap()),bits(accepted));
        let count=owner.devices[0].accepted_samples.len();
        assert!(owner.commit(Some(private.clone()),Frame{time:candidate,records:vec![[f64::NAN;6]]}).is_err());
        assert_eq!(owner.devices[0].accepted_samples.len(),count,"invalid endpoint must not publish a valid midpoint");
        owner.commit(Some(private),Frame{time:candidate,records:vec![[0.;6]]}).unwrap();
        for (sample,frame) in owner.devices[0].accepted_samples.iter().zip(&owner.frames) {
            assert_eq!(sample.time.to_bits(),frame.time.to_bits());
            assert_eq!(sample.values.map(f64::to_bits),frame.records[0].map(f64::to_bits));
        }
        assert_eq!(owner.devices[0].accepted_samples.len(),owner.frames.len());
    }
}
/// Physical records of one accepted time, including both entering port currents.
#[derive(Clone, Debug)]
pub(crate) struct Frame {
    pub time: f64,
    pub records: Vec<[f64; 6]>,
}
/// One request's native model owners and committed records. No trial mutates it.
pub(crate) struct History {
    devices: Vec<Device>,
    frames: Vec<Frame>,
    maximum_step: f64,
    lineage: String,
    initial_events: Vec<f64>,
}
/// Local constitutive current law I=M*V+k with the original native stamp retained.
struct Reduced {
    raw: Trial,
    m: [[f64; 4]; 2],
    k: [f64; 2],
}
/// An immutable numerical companion, never published as an accepted plan.
pub(crate) struct Prepared {
    pub plan: CompiledCircuit,
    pub current_rhs: Vec<f64>,
    pub previous_rhs: Vec<f64>,
    time: f64,
    reduced: Vec<Reduced>,
    nodes: Vec<[NodeId; 4]>,
}

/// Enforce the actual representable interval and delayed-history lookup, not
/// merely an unrounded dt. Exact caller grids refuse rather than changing time.
fn clip_endpoint(
    now: f64,
    candidate: f64,
    cap: f64,
    delays: &[f64],
    exact: bool,
) -> SimResult<f64> {
    if !now.is_finite()
        || !candidate.is_finite()
        || candidate <= now
        || !cap.is_finite()
        || cap <= 0.
    {
        return Err(SimError::invalid("invalid native line time boundary"));
    }
    let valid = |end: f64| end - now <= cap && delays.iter().all(|delay| end - delay <= now);
    if exact {
        return if valid(candidate) {
            Ok(candidate)
        } else {
            Err(SimError::invalid(
                "accepted grid exceeds native line history limit",
            ))
        };
    }
    let mut end = candidate.min(now + cap);
    while end > now && !valid(end) {
        end = end.next_down();
    }
    if !end.is_finite() || end <= now {
        return Err(SimError::new(
            ErrorCode::ResourceExhausted,
            "native line timestep cannot advance",
        ));
    }
    Ok(end)
}
impl Reduced {
    fn new(raw: Trial) -> SimResult<Self> {
        let d = nalgebra::Matrix2::new(
            raw.matrix[4][4],
            raw.matrix[4][5],
            raw.matrix[5][4],
            raw.matrix[5][5],
        );
        let inv = d.try_inverse().ok_or_else(|| {
            SimError::new(
                ErrorCode::NumericalFailure,
                "singular local LTRA current block",
            )
        })?;
        if inv.iter().any(|x| !x.is_finite()) {
            return Err(SimError::invalid("nonfinite local LTRA inverse"));
        }
        let mut m = [[0.; 4]; 2];
        let mut k = [0.; 2];
        for a in 0..2 {
            for b in 0..2 {
                k[a] += inv[(a, b)] * raw.rhs[4 + b];
                for c in 0..4 {
                    m[a][c] -= inv[(a, b)] * raw.matrix[4 + b][c];
                }
            }
        }
        if m.iter().flatten().chain(k.iter()).any(|x| !x.is_finite()) {
            return Err(SimError::invalid("LTRA Schur overflow"));
        }
        Ok(Self { raw, m, k })
    }
    fn endpoint(&self, v: [f64; 4]) -> SimResult<[f64; 6]> {
        let mut out = [v[0], v[1], v[2], v[3], 0., 0.];
        for i in 0..2 {
            out[4 + i] = self.k[i] + (0..4).map(|j| self.m[i][j] * v[j]).sum::<f64>();
        }
        if out.iter().any(|x| !x.is_finite()) {
            return Err(SimError::invalid("nonfinite line endpoint current"));
        }
        for row in 4..6 {
            let terms = (0..6).map(|j| self.raw.matrix[row][j] * out[j]);
            let residual = terms.clone().sum::<f64>() - self.raw.rhs[row];
            let scale = terms.map(f64::abs).sum::<f64>() + self.raw.rhs[row].abs();
            if !residual.is_finite()
                || !scale.is_finite()
                || !(1e-12 + 1e-10 * scale).is_finite()
                || residual.abs() > 1e-12 + 1e-10 * scale
            {
                return Err(SimError::new(
                    ErrorCode::NumericalFailure,
                    "LTRA Schur back-substitution failed",
                ));
            }
        }
        Ok(out)
    }
}
impl Prepared {
    pub fn endpoint(&self, state: &[f64]) -> SimResult<Frame> {
        Ok(Frame {
            time: self.time,
            records: self
                .reduced
                .iter()
                .zip(&self.nodes)
                .map(|(r, n)| r.endpoint(n.map(|id| voltage(state, id))))
                .collect::<SimResult<_>>()?,
        })
    }
}
impl History {
    pub fn present(plan: &CompiledCircuit) -> bool {
        plan.circuit
            .elements
            .iter()
            .any(|e| matches!(e, Element::Ltra { .. }))
    }
    pub fn new(plan: &CompiledCircuit, state: &[f64]) -> SimResult<Self> {
        let path = std::env::var_os("SPICE_LTRA_HOST").ok_or_else(|| {
            SimError::new(
                ErrorCode::Unsupported,
                "set trusted SPICE_LTRA_HOST for LTRA ABI3 transient",
            )
        })?;
        use sha2::Digest;
        let bytes =
            std::fs::read(&path).map_err(|e| SimError::new(ErrorCode::IoError, e.to_string()))?;
        let lineage = format!(
            "ngspice LTRA e8285746c73a8229cf922487c8ccfcf6bea61bce ABI0x00030000 QUAD, compaction disabled; module={} sha256={:x}",
            std::path::Path::new(&path).display(),
            sha2::Sha256::digest(&bytes)
        );
        let mut devices = Vec::new();
        let mut records = Vec::new();
        let mut maximum_step = f64::INFINITY;
        let mut initial_events = Vec::new();
        for e in &plan.circuit.elements {
            if let Element::Ltra {
                id,
                p,
                n,
                p2,
                n2,
                model,
                history_controls,
            } = e
            {
                if model.inductance <= 0. {
                    return Err(SimError::new(
                        ErrorCode::Unsupported,
                        "LTRA transient currently requires positive L",
                    ));
                }
                let c = history_controls.unwrap_or_default();
                c.validate()?;
                if !c.step_limit
                    || c.trunc_dont_cut
                    || c.breakpoint_relative_tolerance != 1.
                    || c.breakpoint_absolute_tolerance != 1.
                {
                    return Err(SimError::new(
                        ErrorCode::Unsupported,
                        "unqualified LTRA transient control profile",
                    ));
                }
                let parameters=Parameters {
                        resistance: model.resistance,
                        inductance: model.inductance,
                        capacitance: model.capacitance,
                        conductance: 0.,
                        length: model.length,
                        breakpoint_relative_tolerance: c.breakpoint_relative_tolerance,
                        breakpoint_absolute_tolerance: c.breakpoint_absolute_tolerance,
                        compact_relative_tolerance: c.compact_relative_tolerance,
                        compact_absolute_tolerance: c.compact_absolute_tolerance,
                        step_limit: u32::from(c.step_limit),
                        trunc_dont_cut: u32::from(c.trunc_dont_cut),
                    };
                let native=Model::new(std::path::Path::new(&path),parameters).map_err(native_error)?;
                let audit_model=Model::new(std::path::Path::new(&path),parameters).map_err(native_error)?;
                let limits = native.limits().map_err(native_error)?;
                maximum_step = maximum_step.min(limits.maximum_step);
                initial_events.push(limits.delay);
                let nodes = [*p, *n, *p2, *n2];
                let v = nodes.map(|id| voltage(state, id));
                let i = ((v[0] - v[1]) - (v[2] - v[3])) * model.dc_conductance();
                records.push([v[0], v[1], v[2], v[3], i, -i]);
                devices.push(Device {
                    id: id.clone(),
                    nodes,
                    model: native,
                    audit_model,
                    accepted_samples:vec![Sample{time:0.,values:[v[0],v[1],v[2],v[3],i,-i]}],
                    memo:AcceptedTrialMemo::default(),
                });
            }
        }
        if devices.is_empty() || !maximum_step.is_finite() || maximum_step <= 0. {
            return Err(SimError::invalid(
                "invalid line history or native maximum step",
            ));
        }
        Ok(Self {
            devices,
            frames: vec![Frame { time: 0., records }],
            maximum_step,
            lineage,
            initial_events,
        })
    }
    pub fn lineage(&self) -> &str {
        &self.lineage
    }
    pub fn last_time(&self) -> f64 {
        self.frames.last().unwrap().time
    }
    pub fn maximum_step(&self) -> f64 {
        self.maximum_step
    }
    pub fn cap_endpoint(&self, candidate: f64, exact: bool) -> SimResult<f64> {
        clip_endpoint(
            self.last_time(),
            candidate,
            self.maximum_step,
            &self.initial_events,
            exact,
        )
    }
    pub fn record_count(&self) -> usize {
        self.frames.len() * self.devices.len()
    }
    pub fn device_count(&self) -> usize {
        self.devices.len()
    }
    pub fn peak_scalars(&self) -> SimResult<usize> {
        let native_bytes = self.devices.iter().try_fold(0u64, |sum, d| {
            let allocation = d.model.allocation().map_err(native_error)?;
            let audit=d.audit_model.allocation().map_err(native_error)?;
            sum.checked_add(allocation.peak_bytes).and_then(|sum|sum.checked_add(audit.peak_bytes)).ok_or_else(|| {
                SimError::new(
                    ErrorCode::ResourceExhausted,
                    "native line allocation overflow",
                )
            })
        })?;
        let native_scalars = usize::try_from(native_bytes.div_ceil(8)).map_err(|_| {
            SimError::new(
                ErrorCode::ResourceExhausted,
                "native line allocation exceeds indexing",
            )
        })?;
        // Retain both native-prefix slots and their simultaneous trial peak.
        // The temporary Rust-to-C replay slice coexists with native scratch;
        // device calls are serial, so one largest slice is sufficient.
        Ok(self
            .frames
            .len()
            .saturating_mul(self.devices.len())
            .saturating_mul(7)
            .saturating_add(self.devices.iter().fold(0usize,|sum,d|
                sum.saturating_add(d.accepted_samples.capacity().saturating_mul(7))))
            // Include fixed owner/memo cells of allocated device capacity,
            // including unused cells and both native wrapper objects.
            // This remains payload accounting, not total process memory.
            .saturating_add(self.devices.capacity().saturating_mul(std::mem::size_of::<Device>()).div_ceil(8))
            .saturating_add(native_scalars)
            .saturating_add(self.frames.len().saturating_add(1).saturating_mul(7)))
    }
    pub fn ensure_budget(&self, other_scalars: usize) -> SimResult<()> {
        if self.peak_scalars()?.saturating_add(other_scalars) > 2_000_000 {
            return Err(SimError::new(
                ErrorCode::ResourceExhausted,
                "line native/history scalar budget exhausted",
            ));
        }
        Ok(())
    }
    fn native_records(&self, index: usize, prefix: Option<&Frame>) -> Vec<Sample> {
        replay_prefix(&self.devices[index].accepted_samples,prefix.map(|f|Sample {
                time: f.time,
                values: f.records[index],
            }))
    }
    fn trial(&self,index:usize,prefix:Option<&Frame>,time:f64)->SimResult<Trial> {
        let device=&self.devices[index];
        let _span=tracing::trace_span!("line_trial",device=%device.id,time_s=time,private_prefix=prefix.is_some()).entered();
        let kind=if prefix.is_some(){TrialPrefix::Private}else{TrialPrefix::Accepted};
        device.memo.evaluate(time,kind,||{
            if prefix.is_some(){device.model.evaluate(&self.native_records(index,prefix),time)}
            else {device.model.evaluate(&device.accepted_samples,time)}.map_err(native_error)
        })
    }
    /// Read delayed event hints before solving. An internal event clips the trial.
    pub fn event(&self, candidate: f64) -> SimResult<Option<f64>> {
        let now = self.frames.last().unwrap().time;
        let mut event = self
            .initial_events
            .iter()
            .copied()
            .filter(|t| *t > now && *t <= candidate)
            .min_by(f64::total_cmp);
        for i in 0..self.devices.len() {
            let raw = self.trial(i,None,candidate)?;
            if raw.breakpoint > now && raw.breakpoint <= candidate {
                event = Some(event.map_or(raw.breakpoint, |old| old.min(raw.breakpoint)));
            }
        }
        Ok(event)
    }
    pub fn source_event(
        &self,
        sources: &crate::sources::BoundSources,
        candidate: f64,
    ) -> SimResult<Option<f64>> {
        delayed_source_event(sources, &self.initial_events, self.last_time(), candidate)
    }
    pub fn prepare(
        &self,
        plan: &CompiledCircuit,
        previous: &[f64],
        time: f64,
        current: &[f64],
        old: &[f64],
        prefix: Option<&Frame>,
    ) -> SimResult<Prepared> {
        let mut stamps = SparseAccumulator::new(plan.unknown_count())?;
        let base = plan
            .conductance_without_lines
            .as_ref()
            .ok_or_else(|| SimError::invalid("missing line-free trial conductance"))?;
        for (r, c, v) in base.entries() {
            stamps.add(r, c, v);
        }
        let mut current_rhs = current.to_vec();
        let mut previous_rhs = old.to_vec();
        let mut reduced = Vec::new();
        let mut nodes = Vec::new();
        let before = prefix.unwrap_or_else(|| self.frames.last().unwrap());
        clip_endpoint(
            before.time,
            time,
            self.maximum_step,
            &self.initial_events,
            true,
        )?;
        for (index, d) in self.devices.iter().enumerate() {
            let r = Reduced::new(self.trial(index,prefix,time)?)?;
            for a in 0..4 {
                let mut offset = -r.raw.rhs[a];
                let mut g = [0.; 4];
                for b in 0..2 {
                    offset += r.raw.matrix[a][4 + b] * r.k[b];
                }
                for c in 0..4 {
                    g[c] = r.raw.matrix[a][c]
                        + (0..2)
                            .map(|b| r.raw.matrix[a][4 + b] * r.m[b][c])
                            .sum::<f64>();
                }
                if let Some(row) = d.nodes[a].unknown() {
                    current_rhs[row] -= offset;
                    // TR needs the actual old port current, not the new companion evaluated
                    // at the old voltage. BE ignores this source-history correction.
                    let old_i = match a {
                        0 => before.records[index][4],
                        1 => -before.records[index][4],
                        2 => before.records[index][5],
                        _ => -before.records[index][5],
                    };
                    previous_rhs[row] += (0..4)
                        .map(|c| g[c] * voltage(previous, d.nodes[c]))
                        .sum::<f64>()
                        - old_i;
                    for c in 0..4 {
                        if let Some(col) = d.nodes[c].unknown() {
                            stamps.add(row, col, g[c]);
                        }
                    }
                }
            }
            nodes.push(d.nodes);
            reduced.push(r);
        }
        let mut trial = plan.clone();
        trial
            .circuit
            .elements
            .retain(|e| !matches!(e, Element::Ltra { .. }));
        trial.conductance_sparse = stamps.to_csc()?;
        trial.conductance = trial.conductance_sparse.to_dense()?;
        trial.conductance_without_lines = None;
        trial.rhs = current_rhs.clone();
        Ok(Prepared {
            plan: trial,
            current_rhs,
            previous_rhs,
            time,
            reduced,
            nodes,
        })
    }
    /// Publishing is one operation after numerical and adaptive gates have passed.
    pub fn commit(&mut self, mid: Option<Frame>, end: Frame) -> SimResult<()> {
        let mut previous = self.frames.last().unwrap().time;
        for f in mid.iter().chain(std::iter::once(&end)) {
            if !f.time.is_finite()
                || f.time <= previous
                || f.records.len() != self.devices.len()
                || f.records.iter().flatten().any(|v| !v.is_finite())
            {
                return Err(SimError::invalid("invalid accepted line frame"));
            }
            previous = f.time;
        }
        // Validation above completes before either representation is published.
        // The ABI records are exact copies, never interpolated or pruned.
        for (index,device) in self.devices.iter_mut().enumerate() {
            for frame in mid.iter().chain(std::iter::once(&end)) {
                device.accepted_samples.push(Sample{time:frame.time,values:frame.records[index]});
            }
        }
        if let Some(mid) = mid {
            self.frames.push(mid);
        }
        self.frames.push(end);
        // Only a fully validated atomic publication changes the revision.
        for device in &self.devices {device.memo.clear();}
        Ok(())
    }
    fn frame(&self, time: f64) -> SimResult<&Frame> {
        self.frames
            .binary_search_by(|f| f.time.total_cmp(&time))
            .map(|i| &self.frames[i])
            .map_err(|_| SimError::invalid("missing exact accepted line time"))
    }
    pub fn kcl_currents(
        &self,
        before: f64,
        after: f64,
        method: Method,
    ) -> SimResult<Vec<(String, [f64; 2])>> {
        let a = self.frame(before)?;
        let b = self.frame(after)?;
        Ok(self
            .devices
            .iter()
            .enumerate()
            .map(|(i, d)| {
                (
                    d.id.clone(),
                    if method == Method::Trapezoidal {
                        [
                            0.5 * a.records[i][4] + 0.5 * b.records[i][4],
                            0.5 * a.records[i][5] + 0.5 * b.records[i][5],
                        ]
                    } else {
                        [b.records[i][4], b.records[i][5]]
                    },
                )
            })
            .collect())
    }
    pub fn audit(&self, time: f64, options: AuditOptions) -> SimResult<Vec<Check>> {
        let index = self
            .frames
            .binary_search_by(|f| f.time.total_cmp(&time))
            .map_err(|_| SimError::invalid("missing line audit frame"))?;
        if index == 0 {
            return Ok(Vec::new());
        }
        let mut checks = Vec::new();
        for (i, d) in self.devices.iter().enumerate() {
            let records = &d.accepted_samples[..index];
            // The audit has a distinct native context, so solver candidate or
            // private-midpoint cache state cannot echo into this check. Prefix
            // reuse is exact and qualified against stateless native replay.
            let raw = d.audit_model.evaluate(records, time).map_err(|error|{d.memo.clear();native_error(error)})?;
            let state = self.frames[index].records[i];
            for row in 4..6 {
                let terms = (0..6).map(|j| raw.matrix[row][j] * state[j]);
                let discrepancy = terms.clone().sum::<f64>() - raw.rhs[row];
                let scale = terms.map(f64::abs).sum::<f64>() + raw.rhs[row].abs();
                checks.push(Check::measured(
                    format!("line_constitutive:{}:{}", d.id, row - 4),
                    discrepancy,
                    options.current_absolute_a + options.relative * scale,
                    "A",
                ));
            }
        }
        self.ensure_budget(0)?;
        Ok(checks)
    }
    pub fn current_error(
        coarse: &Frame,
        fine: &Frame,
        absolute: f64,
        relative: f64,
    ) -> SimResult<f64> {
        if coarse.time.to_bits() != fine.time.to_bits()
            || coarse.records.len() != fine.records.len()
        {
            return Err(SimError::invalid("line LTE frame mismatch"));
        }
        let mut error = 0f64;
        let mut worst = (0usize, 0usize, 0., 0., 0.);
        for (device, (a, b)) in coarse.records.iter().zip(&fine.records).enumerate() {
            for i in 4..6 {
                let scale = absolute + relative * a[i].abs().max(b[i].abs());
                let value = (a[i] - b[i]).abs() / scale;
                if !scale.is_finite() || scale <= 0. || !value.is_finite() {
                    return Err(SimError::invalid("line current LTE overflow"));
                }
                if value > error {
                    error = value;
                    worst = (device, i - 4, a[i], b[i], scale);
                }
            }
        }
        if error > 1. {
            tracing::debug!(
                device = worst.0,
                port = worst.1,
                coarse = worst.2,
                fine = worst.3,
                scale = worst.4,
                line_current_error = error,
                "adaptive_line_current_error_rejected"
            );
        }
        Ok(error)
    }
}

#[cfg(test)]
mod contracts {
    use super::*;
    #[test]
    #[ignore = "known native delayed-knot discontinuity; explicit ABI3 saved-prefix diagnostic only"]
    fn native_delayed_history_knot_has_continuous_held_voltage_current() {
        let input =
            std::path::PathBuf::from(std::env::var_os("SPICE_LTRA_DIAGNOSTIC_INPUT").unwrap());
        assert!(input.is_absolute() && input.is_file());
        let data: serde_json::Value =
            serde_json::from_slice(&std::fs::read(input).unwrap()).unwrap();
        let records: Vec<Sample> = data["records"]
            .as_array()
            .unwrap()
            .iter()
            .map(|s| Sample {
                time: s["time"].as_f64().unwrap(),
                values: serde_json::from_value(s["values"].clone()).unwrap(),
            })
            .collect();
        let request: crate::api::Request = serde_json::from_str(include_str!(
            "../compat/ngspice/ltra-original-mos-driver.request.json"
        ))
        .unwrap();
        let plan = crate::compile::compile(&request.circuit).unwrap();
        // Only parameters are taken from this owner. Native initialization below
        // receives the saved actual nonzero-DC prefix, not this unused frame.
        let owner = History::new(&plan, &vec![0.; plan.unknown_count()]).unwrap();
        let model = &owner.devices[0].model;
        let delay = model.limits().unwrap().delay;
        let knot_index = records
            .iter()
            .position(|s| (s.time - 16.1631575375977e-9).abs() < 1e-22)
            .expect("supplied actual historical knot absent");
        let event = records[knot_index].time + delay;
        let count = records.partition_point(|s| s.time < event);
        let prefix = &records[..count];
        let last = prefix.last().unwrap();
        let mut points = vec![event];
        let mut down = event;
        let mut up = event;
        for _ in 0..4 {
            down = down.next_down();
            up = up.next_up();
            points.extend([down, up]);
        }
        points.sort_by(f64::total_cmp);
        let held: [f64; 4] = last.values[..4].try_into().unwrap();
        let mut witnesses = Vec::new();
        let mut minimum = f64::INFINITY;
        let mut maximum = f64::NEG_INFINITY;
        for time in points {
            let raw = model.evaluate(prefix, time).unwrap();
            let reference = model.evaluate_reference(prefix, time).unwrap();
            assert!(
                raw.matrix
                    .iter()
                    .flatten()
                    .chain(raw.rhs.iter())
                    .zip(
                        reference
                            .matrix
                            .iter()
                            .flatten()
                            .chain(reference.rhs.iter())
                    )
                    .all(|(a, b)| a.to_bits() == b.to_bits()),
                "cache/reference diverged on actual knot"
            );
            let reduced = Reduced::new(raw).unwrap();
            let endpoint = reduced.endpoint(held).unwrap();
            minimum = minimum.min(endpoint[5]);
            maximum = maximum.max(endpoint[5]);
            eprintln!(
                "DELAYED_KNOT t={time:e} offset={:e} delayed_offset={:e} I={:?} k={:?}",
                time - event,
                (time - delay) - records[knot_index].time,
                &endpoint[4..],
                reduced.k
            );
            witnesses.push(serde_json::json!({"time":time,"offset":time-event,"delayed_offset":(time-delay)-records[knot_index].time,"currents":&endpoint[4..],"G":reduced.m,"offset_current":reduced.k,"matrix":raw.matrix,"rhs":raw.rhs}));
        }
        let output =
            std::path::PathBuf::from(std::env::var_os("SPICE_LTRA_DIAGNOSTIC_OUTPUT").unwrap());
        assert!(output.is_absolute() && output.parent().unwrap().is_dir() && !output.exists());
        std::fs::write(output,serde_json::to_vec(&serde_json::json!({"scope":"held voltage on actual prefix immediately before delayed history knot; model-only diagnostic","historical_index":knot_index,"historical_time":records[knot_index].time,"delay":delay,"event":event,"prefix_count":count,"last_record":last.values,"witnesses":witnesses,"current_range":maximum-minimum})).unwrap()).unwrap();
        assert!(
            maximum - minimum < 1e-9,
            "native current jumps across delayed knot: {:e}A",
            maximum - minimum
        );
    }
    #[test]
    fn known_source_corners_reach_each_line_after_its_delay() {
        let plan = crate::compile::compile(
            &crate::netlist::parse("source\nV1 a 0 0\nR1 a 0 1\n.end").unwrap(),
        )
        .unwrap();
        let sources = crate::sources::BoundSources::new(
            &plan,
            &[crate::sources::SourceOverride {
                id: "V1".into(),
                waveform: crate::waveform::Waveform::Pulse {
                    low: 0.,
                    high: 5.,
                    delay_s: 15.9e-9,
                    rise_s: 0.2e-9,
                    fall_s: 0.2e-9,
                    width_s: 15.8e-9,
                    period_s: 32e-9,
                },
            }],
        )
        .unwrap();
        let delay: f64 = 1.0367e-9;
        let first = 15.9e-9 + delay;
        assert_eq!(
            delayed_source_event(&sources, &[delay], 15.9e-9, first.next_up()).unwrap(),
            Some(first)
        );
        let second = (15.9e-9 + 0.2e-9) + delay;
        assert_eq!(
            delayed_source_event(&sources, &[delay], first, second.next_up()).unwrap(),
            Some(second)
        );
        let periodic = (15.9e-9 + 32e-9) + delay;
        assert_eq!(
            delayed_source_event(&sources, &[delay], 47e-9, periodic.next_up()).unwrap(),
            Some(periodic)
        );
        assert!(
            delayed_source_event(&sources, &[delay], first, second.next_down())
                .unwrap()
                .is_none()
        );
    }
    #[test]
    fn delayed_source_events_validate_and_merge_coincident_line_arrivals() {
        let plan = crate::compile::compile(
            &crate::netlist::parse("source\nV1 a 0 0\nR1 a 0 1\n.end").unwrap(),
        )
        .unwrap();
        let sources = crate::sources::BoundSources::new(
            &plan,
            &[crate::sources::SourceOverride {
                id: "V1".into(),
                waveform: crate::waveform::Waveform::Pwl {
                    points: vec![
                        crate::waveform::Point {
                            time_s: 0.,
                            value: 0.,
                        },
                        crate::waveform::Point {
                            time_s: 1e-9,
                            value: 1.,
                        },
                        crate::waveform::Point {
                            time_s: 2e-9,
                            value: 0.,
                        },
                    ],
                },
            }],
        )
        .unwrap();
        let delays = [3e-9, 3e-9, 4e-9];
        let first = delayed_source_event(&sources, &delays, 0., 6e-9)
            .unwrap()
            .unwrap();
        assert_eq!(first, 3e-9);
        let second = delayed_source_event(&sources, &delays, first, 6e-9)
            .unwrap()
            .unwrap();
        assert!((second - 4e-9).abs() < 1e-22);
        let third = delayed_source_event(&sources, &delays, second, 6e-9)
            .unwrap()
            .unwrap();
        assert!((third - 5e-9).abs() < 1e-22);
        assert!(
            delayed_source_event(&sources, &[], 0., 6e-9)
                .unwrap()
                .is_none()
        );
        for delay in [0., -1., f64::NAN, f64::INFINITY] {
            assert!(delayed_source_event(&sources, &[delay], 0., 1.).is_err());
        }
        for (after, until) in [(-1., 1.), (1., 0.), (f64::NAN, 1.), (0., f64::INFINITY)] {
            assert!(delayed_source_event(&sources, &delays, after, until).is_err());
        }
    }
    #[test]
    #[ignore = "diagnostic requires trusted ABI3 provider and fresh absolute SPICE_LTRA_DIAGNOSTIC_OUTPUT"]
    fn actual_committed_prefix_has_consistent_native_right_limit() {
        let mut request: crate::api::Request = serde_json::from_str(include_str!(
            "../compat/ngspice/ltra-original-mos-driver.request.json"
        ))
        .unwrap();
        let crate::api::Analysis::TransientConfigured { options } = &mut request.analysis else {
            unreachable!()
        };
        // Diagnostic stop only; this is not an unchanged original qualification.
        options.stop_s = 17.2e-9;
        let plan = crate::compile::compile(&request.circuit).unwrap();
        let result = crate::configured::run(
            &plan,
            &crate::backend_faer::FaerSparseLu,
            options,
            &false.into(),
        )
        .unwrap();
        let history = result.line_history.unwrap();
        let records = history.native_records(0, None);
        let last = records.last().unwrap();
        let previous = records[records.len() - 2].time;
        let h = last.time - previous;
        let device = &history.devices[0];
        let mut witnesses = Vec::new();
        let mut last_difference = f64::INFINITY;
        for exponent in [4, 10, 20, 30, 40] {
            let time = (last.time + h * 2f64.powi(-exponent)).max(last.time.next_up());
            let raw = device.model.evaluate(&records, time).unwrap();
            let reduced = Reduced::new(raw).unwrap();
            let endpoint = reduced
                .endpoint(last.values[..4].try_into().unwrap())
                .unwrap();
            let currents = [endpoint[4], endpoint[5]];
            let differences = [currents[0] - last.values[4], currents[1] - last.values[5]];
            last_difference = differences[0].abs().max(differences[1].abs());
            eprintln!(
                "RIGHT_LIMIT exponent={exponent} dt={:e} old={:?} new={currents:?} difference={differences:?}",
                time - last.time,
                &last.values[4..]
            );
            witnesses.push(serde_json::json!({"exponent":exponent,"time":time,"dt":time-last.time,"currents":currents,"differences":differences}));
        }
        let mut refinement = Vec::new();
        let mut refinement_difference = 0_f64;
        for path in [0, 1, 2] {
            for step in [1e-12, 1e-13, 1e-14, 1e-15] {
                let time = last.time + step;
                let mid = last.time + (time - last.time) / 2.;
                let coarse_raw = device.model.evaluate(&records, time).unwrap();
                let coarse = Reduced::new(coarse_raw).unwrap();
                let values_at = |time: f64| {
                    std::array::from_fn::<_, 4, _>(|i| {
                        let change = match path {
                            0 => 0.,
                            1 => {
                                (last.values[i] - records[records.len() - 2].values[i]) / h
                                    * (time - last.time)
                            }
                            _ => {
                                [1e-3, 0., -1e-3, 0.][i]
                                    * ((time - last.time) / (last.time + step - last.time))
                            }
                        };
                        last.values[i] + change
                    })
                };
                let coarse_endpoint = coarse.endpoint(values_at(time)).unwrap();
                let half = Reduced::new(device.model.evaluate(&records, mid).unwrap()).unwrap();
                let half_endpoint = half.endpoint(values_at(mid)).unwrap();
                let mut fork = records.clone();
                fork.push(Sample {
                    time: mid,
                    values: half_endpoint,
                });
                let fine_raw = device.model.evaluate(&fork, time).unwrap();
                let fine = Reduced::new(fine_raw).unwrap();
                let fine_endpoint = fine.endpoint(values_at(time)).unwrap();
                let differences = [
                    fine_endpoint[4] - coarse_endpoint[4],
                    fine_endpoint[5] - coarse_endpoint[5],
                ];
                refinement_difference = refinement_difference
                    .max(differences[0].abs())
                    .max(differences[1].abs());
                eprintln!(
                    "SEGMENT_REFINEMENT path={path} dt={:e} coarse={:?} fine={:?} difference={differences:?}",
                    time - last.time,
                    &coarse_endpoint[4..],
                    &fine_endpoint[4..]
                );
                refinement.push(serde_json::json!({"path":path,"time":time,"mid":mid,"step":time-last.time,
                "coarse_currents":&coarse_endpoint[4..],"fine_currents":&fine_endpoint[4..],"differences":differences,
                "coarse_matrix":coarse_raw.matrix,"coarse_rhs":coarse_raw.rhs,"fine_matrix":fine_raw.matrix,"fine_rhs":fine_raw.rhs,
                "coarse_reduced_G":coarse.m,"coarse_offset":coarse.k,"fine_reduced_G":fine.m,"fine_offset":fine.k}));
            }
        }
        let sources = crate::sources::BoundSources::new(&plan, &options.sources).unwrap();
        let state = &result.samples.last().unwrap().values;
        let old_rhs = sources.rhs(last.time).unwrap();
        let policy = crate::newton::NewtonOptions {
            voltage_absolute_tolerance: 1e-12,
            current_absolute_tolerance: 1e-12,
            ..Default::default()
        };
        let mut assembly = Vec::new();
        let mut assembly_difference = 0_f64;
        for step in [1e-12, 1e-13, 1e-14, 1e-15] {
            let time = last.time + step;
            let elapsed = time - last.time;
            let rhs = sources.rhs(time).unwrap();
            let prepared = history
                .prepare(&plan, state, time, &rhs, &old_rhs, None)
                .unwrap();
            let actual = crate::newton::solve_trapezoidal_step(
                &prepared.plan,
                &crate::backend_faer::FaerSparseLu,
                policy,
                state,
                elapsed,
                &prepared.current_rhs,
                &prepared.previous_rhs,
            )
            .unwrap()
            .0;
            // This original output node has only its7.398fF capacitor and line
            // port. Its TR balance has an independent scalar closed form.
            let cap = 7.398e-15;
            let mass = 2. * cap / elapsed;
            let local = &prepared.reduced[0];
            let scalar =
                (mass * last.values[2] - last.values[5] - local.k[1]) / (mass + local.m[1][2]);
            let row = device.nodes[2].unknown().unwrap();
            let difference = actual[row] - scalar;
            assembly_difference = assembly_difference.max(difference.abs());
            eprintln!(
                "SCALAR_TR dt={elapsed:e} global={} scalar={scalar} difference={difference:e}",
                actual[row]
            );
            assembly.push(serde_json::json!({"step":elapsed,"global":actual[row],"scalar":scalar,"difference":difference}));
        }
        let output =
            std::path::PathBuf::from(std::env::var_os("SPICE_LTRA_DIAGNOSTIC_OUTPUT").unwrap());
        assert!(output.is_absolute() && output.parent().unwrap().is_dir() && !output.exists());
        std::fs::write(output, serde_json::to_vec(&serde_json::json!({
            "scope":"17.2ns shortened-stop diagnostic only; actual committed controller prefix",
            "records":records.iter().map(|s|serde_json::json!({"time":s.time,"values":s.values})).collect::<Vec<_>>(),
            "witnesses":witnesses,"held_voltage_refinement":refinement,"scalar_TR":assembly})).unwrap()).unwrap();
        assert!(
            last_difference < 1e-9,
            "native held-voltage current has a finite right-limit jump {last_difference:e}"
        );
        assert!(
            refinement_difference < 1e-9,
            "constant-voltage segment subdivision changes native current {refinement_difference:e}"
        );
        assert!(
            assembly_difference < 1e-10,
            "prepared global TR disagrees with scalar output-cap balance {assembly_difference:e}"
        );
    }
    #[test]
    fn native_boundary_checks_actual_subtraction_and_delayed_lookup() {
        let now = 1e9;
        let cap = 1.05e-6;
        let candidate = now + cap;
        assert!(candidate - now > cap);
        let safe = clip_endpoint(now, candidate, cap, &[cap], false).unwrap();
        assert!(safe < candidate && safe - now <= cap && safe - cap <= now);
        assert!(clip_endpoint(now, candidate, cap, &[cap], true).is_err());
        let mut witnesses = 0;
        for delay in [1e-9, 1.0367e-9, 0.1e-9] {
            for shift in 2..50 {
                for scale in [1., 1.1, 1.3, 1.7] {
                    let old = scale * delay * 2f64.powi(-shift);
                    let end = old + delay;
                    if end - old <= delay && end - delay > old {
                        let safe = clip_endpoint(old, end, delay, &[delay], false).unwrap();
                        assert!(safe - delay <= old);
                        witnesses += 1;
                    }
                }
            }
        }
        assert!(
            witnesses > 0,
            "delayed-lookup floating witness was not exercised"
        );
    }
    #[test]
    fn clamped_equal_voltages_do_not_mask_line_current_error() {
        let a = Frame {
            time: 1.,
            records: vec![[5., 0., 5., 0., 0.01, -0.01]],
        };
        let b = Frame {
            time: 1.,
            records: vec![[5., 0., 5., 0., 0.02, -0.02]],
        };
        assert!(History::current_error(&a, &b, 1e-4, 1e-3).unwrap() > 1.);
        assert!(History::current_error(&a, &b, f64::INFINITY, 1e-3).is_err());
        assert!(
            History::current_error(
                &a,
                &Frame {
                    time: 1.,
                    records: vec![]
                },
                1e-4,
                1e-3
            )
            .is_err()
        );
    }
    #[test]
    fn local_schur_rejects_nonfinite_residual_scale() {
        let mut raw = Trial {
            matrix: [[0.; 6]; 6],
            rhs: [0.; 6],
            breakpoint: f64::INFINITY,
            delay: 1.,
            maximum_step: 1.,
        };
        raw.matrix[4][0] = 1e308;
        raw.matrix[4][1] = -1e308;
        raw.matrix[4][4] = 1.;
        raw.matrix[5][5] = 1.;
        let reduced = Reduced::new(raw).unwrap();
        assert!(reduced.endpoint([1., 1., 0., 0.]).is_err());
        raw.matrix[5][5] = 0.;
        assert!(Reduced::new(raw).is_err());
    }
}
