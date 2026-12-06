//! Independent physical checks over circuit elements and returned MNA states.
//! No audit reads assembled matrices or calls a numerical solver.
use crate::error::{SimError, SimResult};
use serde::Serialize;

#[path = "audit_ac.rs"]
mod ac_checks;
#[path = "audit_configured.rs"]
mod configured_checks;
#[path = "audit_precision.rs"]
mod precision;
#[path = "audit_topology.rs"]
mod topology;
pub use ac_checks::ac;
pub(crate) use ac_checks::ac_at_bias;
pub use configured_checks::configured_step;
pub(crate) use configured_checks::configured_step_with_lines;

/// Explicit check outcome; unavailable evidence is never presented as a pass.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize)]
#[serde(rename_all = "snake_case")]
pub enum CheckStatus {
    Passed,
    Failed,
    NotChecked,
}

/// A discrepancy in SI units and its effective absolute-plus-relative bound.
#[derive(Debug, Clone, Serialize)]
pub struct Check {
    pub id: String,
    pub status: CheckStatus,
    pub discrepancy: Option<f64>,
    pub tolerance: Option<f64>,
    pub unit: &'static str,
    pub reason: Option<String>,
}
impl Check {
    /// Overflow is a failed check with null metrics, preserving valid JSON.
    pub fn measured(
        id: impl Into<String>,
        discrepancy: f64,
        tolerance: f64,
        unit: &'static str,
    ) -> Self {
        let finite = discrepancy.is_finite() && tolerance.is_finite() && tolerance >= 0.;
        Self {
            id: id.into(),
            status: if finite && discrepancy.abs() <= tolerance {
                CheckStatus::Passed
            } else {
                CheckStatus::Failed
            },
            discrepancy: discrepancy.is_finite().then_some(discrepancy),
            tolerance: (tolerance.is_finite() && tolerance >= 0.).then_some(tolerance),
            unit,
            reason: (!finite).then(|| "nonfinite discrepancy or invalid bound".into()),
        }
    }
    /// Record a capability or accuracy claim for which this run has no evidence.
    pub fn not_checked(id: impl Into<String>, unit: &'static str, reason: &str) -> Self {
        Self {
            id: id.into(),
            status: CheckStatus::NotChecked,
            discrepancy: None,
            tolerance: None,
            unit,
            reason: Some(reason.into()),
        }
    }
}

/// Dimensional bounds; relative scaling uses sums of absolute physical terms.
#[derive(Debug, Clone, Copy)]
pub struct AuditOptions {
    pub current_absolute_a: f64,
    pub voltage_absolute_v: f64,
    pub power_absolute_w: f64,
    pub energy_absolute_j: f64,
    pub relative: f64,
}
impl Default for AuditOptions {
    fn default() -> Self {
        Self {
            current_absolute_a: 1e-10,
            voltage_absolute_v: 1e-8,
            power_absolute_w: 1e-10,
            energy_absolute_j: 1e-12,
            relative: 1e-8,
        }
    }
}
impl AuditOptions {
    /// Reject nonpositive or nonfinite dimensional and relative bounds.
    pub fn validate(self) -> SimResult<()> {
        if [
            self.current_absolute_a,
            self.voltage_absolute_v,
            self.power_absolute_w,
            self.energy_absolute_j,
            self.relative,
        ]
        .iter()
        .any(|v| !v.is_finite() || *v <= 0.)
        {
            return Err(SimError::invalid("invalid audit tolerance"));
        }
        Ok(())
    }
}

/// Persistent evidence, including checks deliberately outside the supported profile.
#[derive(Debug, Clone, Serialize)]
pub struct AuditReport {
    pub checks: Vec<Check>,
}
/// Bulk audit reduction with first-seen wire order and a private ID index.
/// The vector cannot be edited while its index is live. No history point or
/// check is skipped; availability, failure severity and tie rules are retained.
pub(crate) struct AuditAccumulator {
    checks:Vec<Check>,
    positions:std::collections::HashMap<String,usize>,
}
impl AuditAccumulator {
    pub(crate) fn new()->Self{Self{checks:Vec::new(),positions:std::collections::HashMap::new()}}
    pub(crate) fn merge_worst(&mut self,other:AuditReport) {
        fn priority(status:CheckStatus)->u8 {
            match status{CheckStatus::Passed=>0,CheckStatus::NotChecked=>1,CheckStatus::Failed=>2}
        }
        fn severity(check:&Check)->f64 {
            if check.status==CheckStatus::Failed && (check.discrepancy.is_none()||check.tolerance.is_none()){return f64::INFINITY;}
            match (check.discrepancy,check.tolerance){(Some(d),Some(t))=>d.abs()/t.max(f64::MIN_POSITIVE),_=>-1.}
        }
        for check in other.checks {
            if let Some(&index)=self.positions.get(&check.id) {
                let existing=&mut self.checks[index];
                if priority(check.status)>priority(existing.status)
                    || (priority(check.status)==priority(existing.status)&&severity(&check)>severity(existing)) {
                    *existing=check;
                }
            }else{
                self.positions.insert(check.id.clone(),self.checks.len());
                self.checks.push(check);
            }
        }
    }
    pub(crate) fn finish(self)->AuditReport{AuditReport{checks:self.checks}}
}
impl AuditReport {
    /// Unavailable checks do not constitute a failure or establish a pass.
    pub fn has_failures(&self) -> bool {
        self.checks.iter().any(|c| c.status == CheckStatus::Failed)
    }
}

use crate::circuit::{Circuit, Element};

/// The branch ordering is the public MNA convention: node voltages first, then
/// voltage-defined branches in element order. Validate before indexing any state.
fn branch_ids(circuit: &Circuit) -> Vec<&str> {
    circuit
        .elements
        .iter()
        .filter_map(|e| match e {
            Element::Voltage { id, .. }
            | Element::Inductor { id, .. }
            | Element::Vcvs { id, .. }
            | Element::BehavioralVoltage { id, .. }
            | Element::Ccvs { id, .. } => Some(id.as_str()),
            _ => None,
        })
        .collect()
}
fn validate_state(circuit: &Circuit, state: &[f64]) -> SimResult<()> {
    circuit.validate()?;
    if state.len() != circuit.nodes.len() - 1 + branch_ids(circuit).len()
        || state.iter().any(|v| !v.is_finite())
    {
        return Err(SimError::invalid(
            "audit requires a finite complete MNA state",
        ));
    }
    Ok(())
}
fn voltage(state: &[f64], node: crate::ids::NodeId) -> f64 {
    node.unknown().map(|i| state[i]).unwrap_or(0.)
}
fn branch_current(circuit: &Circuit, state: &[f64], id: &str) -> SimResult<f64> {
    let index = branch_ids(circuit)
        .iter()
        .position(|name| *name == id)
        .ok_or_else(|| SimError::invalid(format!("audit missing branch {id}")))?;
    Ok(state[circuit.nodes.len() - 1 + index])
}
/// Element equations reconstructed directly, including p-to-n source polarity.
fn dc_currents(circuit: &Circuit, state: &[f64]) -> SimResult<Vec<f64>> {
    let branches = topology::BranchLookup::new(circuit, state)?;
    circuit
        .elements
        .iter()
        .map(|e| {
            let (p, n) = e.terminals();
            let v = voltage(state, p) - voltage(state, n);
            let current = match e {
                Element::MutualInductance{..} => 0.,
                Element::PspiceSwitch {
                    cp,
                    cn,
                    ron,
                    roff,
                    von,
                    voff,
                    ..
                } => {
                    crate::pspice_switch::SwitchModel {
                        ron: *ron,
                        roff: *roff,
                        von: *von,
                        voff: *voff,
                    }
                    .linearize(v, voltage(state, *cp) - voltage(state, *cn))?
                    .current
                }
                Element::Mos1Channel {
                    p,
                    n,
                    gate,
                    bulk,
                    model,
                    ..
                } => independent_mos1_current(
                    *model,
                    [*p, *gate, *n, *bulk].map(|node| voltage(state, node)),
                )?,
                Element::GummelPoon{model,..} => {let (nodes,_) = e.native_gp().expect("matched GP"); model.evaluate(&nodes,state)?.currents[0]},
                // This scalar path is supplemented by four terminal currents below.
                Element::Ltra {..} | Element::Vbic {..} | Element::Bsim482 {..} | Element::Bsim1 {..} | Element::Bsim330 { .. } | Element::BsimSoiFdReference { .. } => 0.,
                Element::BehavioralResistor {cp,cn,expression,..} => {
                    // Independent value-only expression reconstruction, not the
                    // production AD model or its compiled Jacobian.
                    let resistance=reference_expression(expression,voltage(state,*cp)-voltage(state,*cn))?;
                    if resistance==0. {return Err(SimError::invalid("audit zero behavioral resistance"));}
                    v/resistance
                },
                Element::Resistor { ohms, .. } => v / ohms,
                Element::JunctionStorage { .. } => 0.,
                Element::SpiceDiode { model, .. } => {
                    if let Some(b)=model.breakdown {
                        if v < -b.knee_volts {
                            // Independently reconstruct avalanche in log space.
                            -(model.saturation_amps.ln()+b.current_scale.ln()+(-v-b.knee_volts)/b.thermal_volts).exp()
                        } else if v < -3.*model.thermal_volts {
                            let ratio=3.*model.thermal_volts/(-v*std::f64::consts::E);
                            -model.saturation_amps+model.saturation_amps*ratio.powi(3)
                        } else {model.saturation_amps*(v/model.thermal_volts).exp_m1()}
                    } else {model.saturation_amps * (v / model.thermal_volts).exp_m1()}
                }
                Element::Capacitor { .. } => 0.,
                Element::Current { amps, .. } => *amps,
                Element::Diode {
                    saturation_amps,
                    thermal_volts,
                    ..
                }
                | Element::DiodeWithCapacitance {
                    saturation_amps,
                    thermal_volts,
                    ..
                } => saturation_amps * (v / thermal_volts).exp_m1(),
                Element::Vccs {
                    cp, cn, siemens, ..
                } => siemens * (voltage(state, *cp) - voltage(state, *cn)),
                Element::Cccs {
                    control_id, gain, ..
                } => gain * branches.get(control_id)?,
                // Independent physical reconstruction, not the production
                // contribution evaluator or its compiled derivative columns.
                Element::VoltageScaledCccs {cp,cn,control_id,gain,voltage_coefficient,factor_offset,..} =>
                    gain*branches.get(control_id)?*
                        (factor_offset+voltage_coefficient*(voltage(state,*cp)-voltage(state,*cn))),
                _ => branches.get(e.id())?,
            };
            if !current.is_finite() {
                return Err(SimError::new(
                    crate::error::ErrorCode::NumericalFailure,
                    "audit device current overflow",
                ));
            }
            Ok(current)
        })
        .collect()
}
fn kcl_checks(
    circuit: &Circuit,
    state: &[f64],
    currents: &[f64],
    options: AuditOptions,
    gmin: Option<f64>,
    charge_history: Option<(&[f64], f64)>,
) -> SimResult<Vec<Check>> {
    kcl_checks_with_lines(circuit,state,currents,options,gmin,charge_history,None)
}
fn kcl_checks_with_lines(
    circuit: &Circuit,
    state: &[f64],
    currents: &[f64],
    options: AuditOptions,
    gmin: Option<f64>,
    charge_history: Option<(&[f64], f64)>,
    line_currents:Option<&[(String,[f64;2])]>,) -> SimResult<Vec<Check>> {
    kcl_checks_with_native_rule(circuit,state,currents,options,gmin,charge_history,line_currents,NativeChargeRule::BackwardEuler)
}

#[derive(Clone, Copy)]
enum NativeChargeRule { BackwardEuler, Trapezoidal }

/// Reconstruct native endpoint currents independently of the production MNA.
/// TR uses averaged conduction plus a full charge difference, whereas BE uses
/// endpoint conduction. The rule affects only native full-state QC devices.
#[allow(clippy::too_many_arguments)]
fn kcl_checks_with_native_rule(
    circuit: &Circuit, state: &[f64], currents: &[f64], options: AuditOptions,
    gmin: Option<f64>, charge_history: Option<(&[f64],f64)>,
    line_currents: Option<&[(String,[f64;2])]>, native_rule: NativeChargeRule,
) -> SimResult<Vec<Check>> {
    // Topology is constant across these node checks. Reconstruct role membership
    // once, rather than scanning/allocating every native device for every node.
    // This is derived from element metadata, not assembled solver matrices.
    let auxiliary:std::collections::BTreeSet<_>=circuit.elements.iter()
        .filter_map(Element::native_vbic)
        .flat_map(|(nodes,model)|model.auxiliary_nodes(&nodes)).collect();
    let mut sums = vec![0.; circuit.nodes.len()];
    let mut scales = sums.clone();
    for (element, current) in circuit.elements.iter().zip(currents) {
        if let Element::Ltra {p,n,p2,n2,model,..}=element {
            let ports=if let Some(lines)=line_currents {lines.iter().find(|(id,_)|id==element.id()).map(|(_,i)|*i).ok_or_else(||SimError::invalid("missing physical line current"))?}
            else {if charge_history.is_some(){return Err(SimError::new(crate::error::ErrorCode::Unsupported,"LTRA transient audit history unavailable"));}let i=((voltage(state,*p)-voltage(state,*n))-(voltage(state,*p2)-voltage(state,*n2)))/(model.resistance*model.length);[i,-i]};
            for (node,current) in [(*p,ports[0]),(*n,-ports[0]),(*p2,ports[1]),(*n2,-ports[1])] {
                sums[node.0]+=current;
                scales[node.0]+=current.abs();
            }
            continue;
        }
        if let Some((nodes,model))=element.native_vbic(){
            if let Some((previous,h)) = charge_history {
                let after = model.evaluate_dynamic_reference(&nodes,state)?;
                let before = model.evaluate_dynamic_reference(&nodes,previous)?;
                for (r,node) in nodes.iter().enumerate() {
                    let conduction = if matches!(native_rule, NativeChargeRule::Trapezoidal) {
                        0.5 * before.currents[r] + 0.5 * after.currents[r]
                    } else { after.currents[r] };
                    let current = conduction + (after.charges[r] - before.charges[r]) / h;
                    sums[node.0] += current;
                    scales[node.0] += current.abs();
                }
                continue;
            }
            let trial=model.evaluate(&nodes,state)?;
            for (node,current) in nodes.iter().zip(trial.currents){sums[node.0]+=current;scales[node.0]+=current.abs();}continue;
        }
        if let Some((nodes,model))=element.native_bsim482(){
            if charge_history.is_some(){return Err(SimError::new(crate::error::ErrorCode::Unsupported,"BSIM4 dynamic audit unavailable"));}
            let trial=model.evaluate(&nodes,state)?;
            for (node,current) in nodes.iter().zip(trial.currents){sums[node.0]+=current;scales[node.0]+=current.abs();}continue;
        }
        if let Some((nodes,model))=element.native_bsim1(){
            if charge_history.is_some(){return Err(SimError::new(crate::error::ErrorCode::Unsupported,"BSIM1 dynamic audit unavailable"));}
            let trial=model.evaluate(&nodes,state)?;
            for (node,current) in nodes.iter().zip(trial.currents){sums[node.0]+=current;scales[node.0]+=current.abs();}continue;
        }
        if let Some((nodes,model))=element.native_gp(){
            if charge_history.is_some(){return Err(SimError::new(crate::error::ErrorCode::Unsupported,"Gummel-Poon dynamic audit unavailable"));}
            let trial=model.evaluate(&nodes,state)?;
            for (node,current) in nodes.iter().zip(trial.currents){sums[node.0]+=current;scales[node.0]+=current.abs();}continue;
        }
        if let Some((nodes, model)) = element.native_mos() {
            let values = model.evaluate(crate::bsim330::voltages(nodes, state))?;
            let history = charge_history
                .map(|(previous, h)| {
                    model
                        .evaluate(crate::bsim330::voltages(nodes, previous))
                        .and_then(|old| Ok((old.require_charge()?, values.require_charge()?, h)))
                })
                .transpose()?;
            for (index, node) in nodes.into_iter().enumerate() {
                let current = values.current[index]
                    + history
                        .as_ref()
                        .map_or(0.0, |(old, new, h)| (new[index] - old[index]) / h);
                sums[node.0] += current;
                scales[node.0] += current.abs();
            }
            continue;
        }
        if let (
            Element::Mos1Channel {
                p,
                n,
                gate,
                bulk,
                model,
                ..
            },
            Some((previous, h)),
        ) = (element, charge_history)
        {
            if model.oxide_farads != 0. {
                let terminals = [*p, *gate, *n, *bulk];
                let before = model.meyer(terminals.map(|node| voltage(previous, node)))?;
                let after = model.meyer(terminals.map(|node| voltage(state, node)))?;
                for (index, node) in [*n, *p, *bulk].into_iter().enumerate() {
                    let dv = (voltage(state, *gate) - voltage(state, node))
                        - (voltage(previous, *gate) - voltage(previous, node));
                    let displacement = (0.5 * before[index] + 0.5 * after[index]) * dv / h;
                    sums[gate.0] += displacement;
                    sums[node.0] -= displacement;
                    scales[gate.0] += displacement.abs();
                    scales[node.0] += displacement.abs();
                }
            }
        }
        let (p, n) = element.terminals();
        sums[p.0] += current;
        sums[n.0] -= current;
        scales[p.0] += current.abs();
        scales[n.0] += current.abs();
    }
    // Include the reference node: its balance is useful even though MNA omits its row.
    for node in 1..circuit.nodes.len() {
        if auxiliary.contains(&crate::ids::NodeId(node)){continue;}
        let shunt = gmin.unwrap_or(0.) * state[node - 1];
        sums[node] += shunt;
        sums[0] -= shunt;
        scales[node] += shunt.abs();
        scales[0] += shunt.abs();
    }
    Ok(sums
        .iter()
        .enumerate()
        .map(|(i, value)| {
            Check::measured(
                if auxiliary.contains(&crate::ids::NodeId(i)){format!("device_state:{}",circuit.nodes[i])}else{format!("kcl:{}", circuit.nodes[i])},
                *value,
                options.current_absolute_a + options.relative * scales[i],
                if auxiliary.contains(&crate::ids::NodeId(i)){"1"}else{"A"},
            )
        })
        .collect())
}

/// Audit a DC state independently of assembly and solver convergence. Explicit
/// fixed Gmin is audited as part of the effective circuit, never silently omitted.
pub fn dc(
    circuit: &Circuit,
    state: &[f64],
    options: AuditOptions,
    gmin: Option<f64>,
) -> SimResult<AuditReport> {
    options.validate()?;
    validate_state(circuit, state)?;
    if gmin.is_some_and(|g| !g.is_finite() || g <= 0. || g > 1.) {
        return Err(SimError::invalid("invalid audit Gmin"));
    }
    let currents = dc_currents(circuit, state)?;
    let mut checks = kcl_checks(circuit, state, &currents, options, gmin, None)?;
    checks.extend(constraint_checks(circuit, state, options)?);
    checks.push(power_check(circuit, state, &currents, options, gmin)?);
    if gmin.is_some() {
        checks.push(Check::not_checked(
            "unregularized_physics",
            "A",
            "explicit fixed Gmin is included in the effective circuit",
        ));
    }
    Ok(AuditReport { checks })
}

// Independent value-only reconstruction: do not call the production AD
// evaluator or read its Jacobian while checking the constitutive relation.
fn reference_expression(expr:&crate::expression::Expr,input:f64)->SimResult<f64> {
    use crate::expression::Expr;
    fn value(expr:&Expr,input:f64,depth:usize,left:&mut usize)->SimResult<f64> {
        if depth>64||*left==0{return Err(SimError::invalid("audit expression budget exceeded"));}
        *left-=1;
        let result=match expr {
            Expr::Sin(a)=>value(a,input,depth+1,left)?.sin(),
            Expr::Cos(a)=>value(a,input,depth+1,left)?.cos(),
            Expr::Tan(a)=>value(a,input,depth+1,left)?.tan(),
            Expr::Atan(a)=>value(a,input,depth+1,left)?.atan(),
            Expr::Sqrt(a)=>value(a,input,depth+1,left)?.sqrt(),
            Expr::Floor(a)=>value(a,input,depth+1,left)?.floor(),
            Expr::NearestEven(a)=>value(a,input,depth+1,left)?.round_ties_even(),
            Expr::Ceil(a)=>value(a,input,depth+1,left)?.ceil(),
            Expr::Truncate(a)=>value(a,input,depth+1,left)?.trunc(),
            Expr::Abs(a)=>value(a,input,depth+1,left)?.abs(),
            Expr::Asin(a)=>value(a,input,depth+1,left)?.asin(),
            Expr::Acos(a)=>value(a,input,depth+1,left)?.acos(),

            Expr::Input=>input, Expr::Constant(v)=>*v,
            Expr::Min(a,b)|Expr::Max(a,b)=>{
                // Independent value-only audit still checks both domains.
                let x=value(a,input,depth+1,left)?;let y=value(b,input,depth+1,left)?;
                if matches!(expr,Expr::Min(..)){if x>y {y}else{x}}else if x>y {x}else{y}
            },
            Expr::Add(a,b)=>value(a,input,depth+1,left)?+value(b,input,depth+1,left)?,
            Expr::Multiply(a,b)=>value(a,input,depth+1,left)?*value(b,input,depth+1,left)?,
            Expr::Divide(a,b)=>value(a,input,depth+1,left)?/value(b,input,depth+1,left)?,
            Expr::Exp(a)=>value(a,input,depth+1,left)?.exp(),
            Expr::Log(a)=>value(a,input,depth+1,left)?.ln(),
        };
        if !result.is_finite(){return Err(SimError::invalid("audit expression domain/overflow"));}
        Ok(result)
    }
    value(expr,input,0,&mut 1024)
}

/// Check voltage-defined source equations separately from node conservation.
fn constraint_checks(
    circuit: &Circuit,
    state: &[f64],
    options: AuditOptions,
) -> SimResult<Vec<Check>> {
    let mut checks = Vec::new();
    for element in &circuit.elements {
        let (p, n) = element.terminals();
        let actual = voltage(state, p) - voltage(state, n);
        let expected = match element {
            Element::Voltage { volts, .. } => *volts,
            Element::Inductor { .. } => 0.,
            Element::Vcvs { cp, cn, gain, .. } => {
                gain * (voltage(state, *cp) - voltage(state, *cn))
            }
            Element::BehavioralVoltage {cp,cn,expression,..} => {
                reference_expression(expression,voltage(state,*cp)-voltage(state,*cn))?
            }
            Element::Ccvs {
                control_id, ohms, ..
            } => ohms * branch_current(circuit, state, control_id)?,
            _ => continue,
        };
        checks.push(Check::measured(
            format!("constraint:{}", element.id()),
            actual - expected,
            options.voltage_absolute_v + options.relative * (actual.abs() + expected.abs()),
            "V",
        ));
    }
    Ok(checks)
}

/// Passive sign convention: supplying sources contribute negative absorbed power.
fn power_check(
    circuit: &Circuit,
    state: &[f64],
    currents: &[f64],
    options: AuditOptions,
    gmin: Option<f64>,
) -> SimResult<Check> {
    let mut sum = 0.;
    let mut scale = 0.;
    for (element, current) in circuit.elements.iter().zip(currents) {
        let (p, n) = element.terminals();
        let power = if let Element::Ltra {p2,n2,model,..}=element {
            let drop=(voltage(state,p)-voltage(state,n))
                -(voltage(state,*p2)-voltage(state,*n2));
            drop*(drop/(model.resistance*model.length))
        } else if let Some((nodes,model))=element.native_vbic(){
            let values=model.evaluate(&nodes,state)?;nodes.iter().zip(values.currents).filter(|(node,_)|!circuit.is_auxiliary(**node)).map(|(node,current)|voltage(state,*node)*current).sum()
        } else if let Some((nodes,model))=element.native_bsim1(){
            let values=model.evaluate(&nodes,state)?;nodes.iter().zip(values.currents).map(|(node,current)|voltage(state,*node)*current).sum()
        } else if let Some((nodes,model))=element.native_gp(){
            let values=model.evaluate(&nodes,state)?;nodes.iter().zip(values.currents).map(|(node,current)|voltage(state,*node)*current).sum()
        } else if let Some((nodes,model))=element.native_bsim482(){
            let values=model.evaluate(&nodes,state)?;nodes.iter().zip(values.currents).map(|(node,current)|voltage(state,*node)*current).sum()
        } else if let Some((nodes, model)) = element.native_mos() {
            let bias = crate::bsim330::voltages(nodes, state);
            bias.into_iter()
                .zip(model.evaluate(bias)?.current)
                .map(|(v, i)| v * i)
                .sum()
        } else {
            (voltage(state, p) - voltage(state, n)) * current
        };
        sum += power;
        scale += power.abs();
    }
    for (i,value) in state.iter().take(circuit.nodes.len() - 1).enumerate() {
        if circuit.is_auxiliary(crate::ids::NodeId(i+1)){continue;}
        let power = gmin.unwrap_or(0.) * value * value;
        sum += power;
        scale += power.abs();
    }
    Ok(Check::measured(
        "power_balance",
        sum,
        options.power_absolute_w + options.relative * scale,
        "W",
    ))
}

/// Audit one accepted backward-Euler step with constant nominal sources. The
/// discrete identity includes BE numerical dissipation, 0.5*C*deltaV^2 and
/// 0.5*L*deltaI^2, rather than incorrectly requiring exact continuous energy.
pub fn backward_euler_step(
    circuit: &Circuit,
    previous: &[f64],
    state: &[f64],
    step_s: f64,
    options: AuditOptions,
) -> SimResult<AuditReport> {
    backward_euler_step_with_lines(circuit,previous,state,step_s,options,None)
}
fn backward_euler_step_with_lines(
    circuit: &Circuit,
    previous: &[f64],
    state: &[f64],
    step_s: f64,
    options: AuditOptions,
    line_currents:Option<&[(String,[f64;2])]>,) -> SimResult<AuditReport> {
    options.validate()?;
    if line_currents.is_none()&&circuit.elements.iter().any(|e|matches!(e,Element::Ltra{..})){return Err(SimError::new(crate::error::ErrorCode::Unsupported,"LTRA transient audit history unavailable"));}
    validate_state(circuit, previous)?;
    validate_state(circuit, state)?;
    if !step_s.is_finite() || step_s <= 0. {
        return Err(SimError::invalid("invalid audit timestep"));
    }
    if circuit
        .elements
        .iter()
        .any(|e| matches!(e, Element::BsimSoiFdReference { .. }))
    {
        return Err(SimError::new(
            crate::error::ErrorCode::Unsupported,
            "SOI FD charge audit is unavailable",
        ));
    }
    let mut currents = dc_currents(circuit, state)?;
    let mut energy = 0.;
    let mut energy_scale = 0.;
    let mut nonlinear_storage = false;
    let mut checks = constraint_checks(circuit, state, options)?;
    for (element, current) in circuit.elements.iter().zip(&mut currents) {
        let (p, n) = element.terminals();
        let v = voltage(state, p) - voltage(state, n);
        let old_v = voltage(previous, p) - voltage(previous, n);
        let term = match element {
            Element::Mos1Channel { model, .. } if model.oxide_farads != 0. => {
                // Meyer is a branch displacement law, not a stored-energy state function.
                nonlinear_storage = true;
                step_s * v * *current
            }
            Element::Ltra {..} | Element::Vbic {..} | Element::Bsim482 {..} | Element::Bsim1 {..} | Element::GummelPoon {..} | Element::Bsim330 { .. } => {
                nonlinear_storage = true;
                0.
            }
            Element::SpiceDiode { model, .. } | Element::JunctionStorage { model, .. } => {
                let q = independent_element_charge(element,*model,state)?;
                let old = independent_element_charge(element,*model,previous)?;
                *current += (q - old) / step_s;
                nonlinear_storage |= model.has_charge();
                step_s * v * *current
            }
            Element::DiodeWithCapacitance { farads, .. } => {
                let conduction = *current;
                let displacement = farads * (v - old_v) / step_s;
                *current += displacement;
                farads * v * (v - old_v) + step_s * v * conduction
            }
            Element::Capacitor { farads, .. } => {
                *current = farads * (v - old_v) / step_s;
                farads * v * (v - old_v)
            }
            Element::Inductor { henries, .. } => {
                let old_i = branch_current(circuit, previous, element.id())?;
                let mut flux_change=henries*(*current-old_i);
                for (first,second,m) in crate::mutual_inductance::pairs(circuit)? {
                    let other=if first==element.id(){second}else if second==element.id(){first}else{continue};
                    flux_change+=m*(branch_current(circuit,state,other)?-branch_current(circuit,previous,other)?);
                }
                let expected = flux_change / step_s;
                checks.retain(|c| c.id != format!("constraint:{}", element.id()));
                checks.push(Check::measured(
                    format!("constraint:{}", element.id()),
                    v - expected,
                    options.voltage_absolute_v + options.relative * (v.abs() + expected.abs()),
                    "V",
                ));
                *current * flux_change
            }
            _ => step_s * v * *current,
        };
        energy += term;
        energy_scale += term.abs();
    }
    checks.extend(kcl_checks_with_lines(
        circuit,
        state,
        &currents,
        options,
        None,
        Some((previous, step_s)), line_currents,
    )?);
    precision::apply(circuit,previous,state,state,step_s,false,&currents,&mut checks)?;
    if nonlinear_storage {
        checks.push(Check::not_checked(
            "be_energy_balance",
            "J",
            "nonlinear or distributed line stored-energy and BE dissipation audit is not implemented",
        ));
    } else {
        checks.push(Check::measured(
            "be_energy_balance",
            energy,
            options.energy_absolute_j + options.relative * energy_scale,
            "J",
        ));
    }
    Ok(AuditReport { checks })
}

/// Value-only independent reconstruction of the VAF-only diffusion product.
/// This deliberately does not call the production coupled charge/Jacobian.
fn independent_element_charge(element:&crate::circuit::Element,model:crate::spice_diode::SpiceDiodeModel,state:&[f64])->SimResult<f64> {
    let (p,n)=element.terminals();let be=voltage(state,p)-voltage(state,n);
    let mut q=independent_junction_charge(model,be);
    if let crate::circuit::Element::JunctionStorage{early_effect:Some(control),..}=element {
        // The control domain belongs to the model, even when forward diffusion
        // is inactive. Finite node potentials can overflow their difference.
        let bc=voltage(state,control.cp)-voltage(state,control.cn);
        let factor=1.-bc/control.volts;
        if !bc.is_finite() || !factor.is_finite() || factor<=0. {
            return Err(SimError::invalid("audit forward Early charge domain/overflow"));
        }
        if be>0. {
            // Form physical current first: TT*IS can overflow despite finite TT*I.
            let diffusion=model.transit_seconds*(model.saturation_amps*(be/model.thermal_volts).exp_m1());
            q-=diffusion*(bc/control.volts);
        }
    }
    if !q.is_finite() {return Err(SimError::invalid("audit junction charge overflow"));}
    Ok(q)
}

// Independently reconstruct the SPICE depletion integral and transport charge;
// audits never consume the model evaluator, compiled Jacobian or matrix stamps.
fn independent_junction_charge(m: crate::spice_diode::SpiceDiodeModel, v: f64) -> f64 {
    let threshold = m.forward_coefficient * m.junction_volts;
    let depletion = if v < threshold {
        // log1p/expm1 preserve Q for |V/VJ| below one floating-point ulp.
        -m.junction_volts * m.junction_farads / (1. - m.grading)
            * ((1. - m.grading)*(-v/m.junction_volts).ln_1p()).exp_m1()
    } else {
        let a = 1. - m.forward_coefficient;
        let base = -m.junction_volts * m.junction_farads / (1. - m.grading)
            * ((1. - m.grading)*(-m.forward_coefficient).ln_1p()).exp_m1();
        base + m.junction_farads / a.powf(1. + m.grading)
            * ((1. - m.forward_coefficient * (1. + m.grading)) * (v - threshold)
                + m.grading / (2. * m.junction_volts) * (v * v - threshold * threshold))
    };
    depletion + m.transit_seconds * (m.saturation_amps * (v / m.thermal_volts).exp_m1())
}

impl AuditReport {
    /// Retain the worst normalized discrepancy per identifier across a waveform.
    /// Space is bounded by circuit size rather than sample count.
    pub fn merge_worst(&mut self, other: Self) {
        // A later point cannot erase an earlier unavailable physical claim;
        // an actual failure always dominates either unavailable or passed data.
        fn priority(status: CheckStatus) -> u8 {
            match status {CheckStatus::Passed=>0,CheckStatus::NotChecked=>1,CheckStatus::Failed=>2}
        }
        fn severity(c: &Check) -> f64 {
            if c.status == CheckStatus::Failed && (c.discrepancy.is_none() || c.tolerance.is_none())
            {
                return f64::INFINITY;
            }
            match (c.discrepancy, c.tolerance) {
                (Some(d), Some(t)) => d.abs() / t.max(f64::MIN_POSITIVE),
                _ => -1.,
            }
        }
        for check in other.checks {
            if let Some(existing) = self.checks.iter_mut().find(|c| c.id == check.id) {
                if priority(check.status)>priority(existing.status)
                    || (priority(check.status)==priority(existing.status)
                        && severity(&check)>severity(existing)) {
                    *existing = check;
                }
            } else {
                self.checks.push(check);
            }
        }
    }
}

#[cfg(test)]
mod indexed_report_contracts {
    use super::*;
    fn report(checks:Vec<Check>)->AuditReport{AuditReport{checks}}
    #[test]
    fn indexed_merging_retains_first_order_unavailable_claims_and_strongest_failure() {
        let mut accumulator=AuditAccumulator::new();
        accumulator.merge_worst(report(vec![Check::measured("a",0.1,1.,"A"),Check::not_checked("b","V","first unavailable")]));
        accumulator.merge_worst(report(vec![Check::not_checked("a","A","unavailable beats passing"),Check::measured("b",2.,1.,"V"),Check::measured("c",0.,1.,"A")]));
        accumulator.merge_worst(report(vec![Check::measured("a",0.,1.,"A"),Check::measured("b",f64::NAN,1.,"V")]));
        let result=accumulator.finish();
        assert_eq!(result.checks.iter().map(|c|c.id.as_str()).collect::<Vec<_>>(),["a","b","c"]);
        assert_eq!(result.checks[0].status,CheckStatus::NotChecked);
        assert_eq!(result.checks[0].reason.as_deref(),Some("unavailable beats passing"));
        assert_eq!(result.checks[1].status,CheckStatus::Failed);
        assert_eq!(result.checks[1].discrepancy,None);
        assert_eq!(result.checks[2].status,CheckStatus::Passed);
    }
    #[test]
    fn severity_uses_error_divided_by_tolerance_and_preserves_partial_unavailable_metrics() {
        let mut indexed=AuditAccumulator::new();
        indexed.merge_worst(report(vec![Check::measured("scaled",100.,10.,"A")]));
        // Forty tolerances is worse than ten, despite a smaller raw error.
        indexed.merge_worst(report(vec![Check::measured("scaled",-4.,0.1,"A")]));
        indexed.merge_worst(report(vec![Check::not_checked("partial","A","no metrics")]));
        let mut partial=Check::not_checked("partial","A","known partial metric; required scope unavailable");
        partial.discrepancy=Some(0.);partial.tolerance=Some(1.);
        indexed.merge_worst(report(vec![partial]));
        let result=indexed.finish();
        assert_eq!(result.checks[0].discrepancy,Some(-4.));
        assert_eq!(result.checks[1].discrepancy,Some(0.));
        assert_eq!(result.checks[1].status,CheckStatus::NotChecked);
    }
    proptest::proptest! {
        #![proptest_config(proptest::test_runner::Config {cases:64,failure_persistence:None,..Default::default()})]
        #[test]
        fn arbitrary_batches_and_duplicate_ids_match_the_retained_reference(
            events in proptest::collection::vec((0_u8..32,0_u8..3,0_u16..100,1_u16..100,proptest::bool::ANY),0..200)
        ) {
            let mut reference=report(Vec::new());let mut indexed=AuditAccumulator::new();
            for (batch,chunk) in events.chunks(17).enumerate() {
                let checks:Vec<_>=chunk.iter().map(|(id,kind,magnitude,scale,negative)|{
                    let id=format!("check/{id}");
                    let tolerance=*scale as f64/10.;let sign=if *negative{-1.}else{1.};
                    let mut check=match kind {
                        0=>Check::measured(id,sign*tolerance*(*magnitude as f64)/100.,tolerance,"A"),
                        1=>Check::not_checked(id,"A","unavailable"),
                        _=>Check::measured(id,sign*tolerance*(2.+(*magnitude as f64)),tolerance,"A")
                    };
                    check.reason=Some(format!("first equal severity must retain batch{batch}"));check
                }).collect();
                reference.merge_worst(report(checks.clone()));indexed.merge_worst(report(checks));
            }
            proptest::prop_assert_eq!(serde_json::to_value(reference).unwrap(),serde_json::to_value(indexed.finish()).unwrap());
        }
    }
    #[test]
    #[ignore="manual merge-only benchmark; normal-entry timings qualify practical benefit"]
    fn representative_large_report_merge_timings() {
        let inputs:Vec<_>=(0..8).map(|step|report((0..2048).map(|i|Check::measured(format!("check/{i:08}"),2.+step as f64,1.,"A")).collect())).collect();
        for repeat in 0..3 {
            let old_inputs=inputs.clone();let new_inputs=inputs.clone();
            let mut old=report(Vec::new());let clock=std::time::Instant::now();
            for input in old_inputs{old.merge_worst(input);}let old_ms=clock.elapsed().as_secs_f64()*1000.;
            let mut indexed=AuditAccumulator::new();let clock=std::time::Instant::now();
            for input in new_inputs{indexed.merge_worst(input);}let new_ms=clock.elapsed().as_secs_f64()*1000.;
            assert_eq!(serde_json::to_value(old).unwrap(),serde_json::to_value(indexed.finish()).unwrap());
            eprintln!("AUDIT_INDEX_BENCH repeat={repeat} ids=2048 batches=8 reference_ms={old_ms} indexed_ms={new_ms}");
        }
    }
}

/// Compare an explicitly rerun finer waveform at exactly shared coarse sample
/// times. This reports observed change, not a rigorous global error estimate.
/// No interpolation, extrapolation, solver rerun or hidden resource expansion occurs.
pub fn compare_refinement(
    coarse: &[crate::transient::Sample],
    fine: &[crate::transient::Sample],
    signal: usize,
    absolute: f64,
    relative: f64,
    unit: &'static str,
) -> SimResult<Check> {
    if !absolute.is_finite()
        || absolute <= 0.
        || !relative.is_finite()
        || relative <= 0.
        || !["V", "A"].contains(&unit)
        || coarse.is_empty()
        || fine.len() <= coarse.len()
        || fine.len() > 100_000
    {
        return Err(SimError::invalid("invalid refinement comparison"));
    }
    for samples in [coarse, fine] {
        if samples.iter().any(|s| {
            !s.time_s.is_finite()
                || s.time_s < 0.
                || signal >= s.values.len()
                || !s.values[signal].is_finite()
        }) || samples.windows(2).any(|w| w[0].time_s >= w[1].time_s)
        {
            return Err(SimError::invalid(
                "invalid refinement axis or selected signal",
            ));
        }
    }
    if coarse.last().unwrap().time_s != fine.last().unwrap().time_s {
        return Err(SimError::invalid("refinement stop times differ"));
    }
    let mut report = AuditReport { checks: Vec::new() };
    for sample in coarse {
        let index = fine
            .binary_search_by(|s| s.time_s.total_cmp(&sample.time_s))
            .map_err(|_| {
                SimError::invalid("refinement requires exactly shared coarse sample times")
            })?;
        let (a, b) = (sample.values[signal], fine[index].values[signal]);
        let mut check = Check::measured(
            "timestep_refinement",
            a - b,
            absolute + relative * a.abs().max(b.abs()),
            unit,
        );
        check.reason = Some(format!(
            "observed change at time_s={}; not a global error bound",
            sample.time_s
        ));
        report.merge_worst(AuditReport {
            checks: vec![check],
        });
    }
    Ok(report.checks.remove(0))
}

// Separate current-only reconstruction for KCL/power audits; no production Jacobian is reused.
fn independent_mos1_current(m: crate::mos1::Mos1Model, v: [f64; 4]) -> SimResult<f64> {
    let polarity = if m.p_channel { -1. } else { 1. };
    let drain = polarity * v[0];
    let source = polarity * v[2];
    let low = drain.min(source);
    let span = (drain - source).abs();
    let body = polarity * v[3] - low;
    // Finite terminals can still overflow a differential. Reject before min/max:
    // their NaN-selecting semantics must never turn unknown physics into cutoff.
    if !span.is_finite() || !body.is_finite() {
        return Err(SimError::invalid("nonfinite MOS1 audit voltage difference"));
    }
    // Independently reconstruct the forward-body threshold shift. This is
    // algebraically reduced to a bounded linear shift, rather than calling
    // the production model's root/derivative helper.
    let nominal=m.surface_potential_volts.sqrt();
    let body_shift=if body>0. {
        -0.5*body.min(2.*m.surface_potential_volts)/nominal
    } else {
        (m.surface_potential_volts-body).sqrt()-nominal
    };
    let threshold = polarity * m.threshold_volts
        + m.body_effect_sqrt_volts * body_shift;
    let overdrive = polarity * v[1] - low - threshold;
    if !threshold.is_finite() || !overdrive.is_finite() {
        return Err(SimError::invalid(
            "nonfinite MOS1 audit threshold or overdrive",
        ));
    }
    let over = overdrive.max(0.);
    let active = span.min(over);
    let magnitude = m.beta_amps_per_volt_squared
        * (1. + m.channel_length_modulation_per_volt * span)
        * active
        * (over - 0.5 * active);
    Ok(polarity
        * if drain >= source {
            magnitude
        } else {
            -magnitude
        })
}
