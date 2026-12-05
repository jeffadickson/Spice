//! Linear peak-phasor equations reconstructed from elements, without MNA matrices.
use super::*;
use crate::{ac::AcSample, api::AcSourcePhasor};
use num_complex::Complex64 as C;
use std::collections::BTreeMap;

fn node(state: &[C], id: crate::ids::NodeId) -> C {
    id.unknown().map(|i| state[i]).unwrap_or_default()
}
fn branch(circuit: &Circuit, state: &[C], id: &str) -> SimResult<C> {
    let index = branch_ids(circuit)
        .iter()
        .position(|name| *name == id)
        .ok_or_else(|| SimError::invalid("audit missing complex branch"))?;
    Ok(state[circuit.nodes.len() - 1 + index])
}

/// Audit one linear AC state using peak phasors, passive p-to-n signs and SI
/// units. Nonlinear incremental bias is absent from the public result, so those
/// checks remain explicitly unavailable rather than rerunning a solver here.
pub fn ac(
    circuit: &Circuit,
    sample: &AcSample,
    phasors: &[AcSourcePhasor],
    options: AuditOptions,
) -> SimResult<AuditReport> {
    ac_at_bias(circuit,sample,phasors,options,None)
}

/// Request-local retained bias enables full-node VBIC accounting. This shares
/// the device law, not assembled global matrices or a second operating solve;
/// independent native circuit comparisons remain necessary for model physics.
pub(crate) fn ac_at_bias(circuit:&Circuit,sample:&AcSample,phasors:&[AcSourcePhasor],options:AuditOptions,bias:Option<&[f64]>)->SimResult<AuditReport>{
    options.validate()?;
    circuit.validate()?;
    let omega = std::f64::consts::TAU * sample.frequency_hz;
    if !sample.frequency_hz.is_finite()
        || sample.frequency_hz < 0.
        || !omega.is_finite()
        || sample.values.len() != circuit.nodes.len() - 1 + branch_ids(circuit).len()
        || sample
            .values
            .iter()
            .any(|v| !v.real.is_finite() || !v.imag.is_finite())
        || phasors.len() > 128
    {
        return Err(SimError::invalid(
            "invalid complex audit state/frequency/budget",
        ));
    }
    if bias.is_some_and(|b|b.len()!=sample.values.len()||b.iter().any(|v|!v.is_finite())){return Err(SimError::invalid("invalid retained AC bias"));}
    let mut overrides = BTreeMap::new();
    for p in phasors {
        if !p.real.is_finite()
            || !p.imag.is_finite()
            || !circuit.elements.iter().any(|e| {
                e.id() == p.id && matches!(e, Element::Voltage { .. } | Element::Current { .. })
            })
            || overrides
                .insert(p.id.as_str(), C::new(p.real, p.imag))
                .is_some()
        {
            return Err(SimError::invalid("invalid or duplicate audit AC source"));
        }
    }
    if circuit.elements.iter().any(|e| {
        matches!(e,Element::Vbic{..}) && bias.is_none() || matches!(
            e,
            Element::Bsim482 { .. } | Element::Bsim1 { .. } | Element::GummelPoon { .. } | Element::Bsim330 { .. }
                | Element::BsimSoiFdReference { .. }
                | Element::Mos1Channel { .. }
                | Element::Diode { .. }
                | Element::SpiceDiode { .. }
                | Element::JunctionStorage { .. }
                | Element::DiodeWithCapacitance { .. }
                | Element::PspiceSwitch { .. }
                | Element::BehavioralResistor { .. }
                | Element::VoltageScaledCccs { .. }
        )
    }) {
        return Ok(AuditReport {
            checks: vec![Check::not_checked(
                "independent_physical_audit",
                "",
                if bias.is_some(){"incremental physical accounting is unqualified for this model family"}
                else{"nonlinear AC incremental bias is not retained in the public result"},
            )],
        });
    }
    let state: Vec<_> = sample
        .values
        .iter()
        .map(|v| C::new(v.real, v.imag))
        .collect();
    let mut sums = vec![C::default(); circuit.nodes.len()];
    let mut scales = vec![0.; sums.len()];
    let mut power = C::default();
    let mut power_scale = 0.;
    let mut checks = Vec::new();
    for e in &circuit.elements {
        if let Some((nodes,model))=e.native_vbic(){
            let bias=bias.ok_or_else(||SimError::invalid("missing retained VBIC bias"))?;
            let trial=model.evaluate_dynamic_reference(&nodes,bias)?;let reference=model.require_charge()?.reference_current_amperes;
            for (row,target) in nodes.iter().enumerate(){
                let mut current=C::default();let mut scale=0.;
                for (col,input) in nodes.iter().enumerate(){let term=C::new(trial.jacobian[row*nodes.len()+col],omega*trial.capacitance[row*nodes.len()+col])*node(&state,*input);current+=term;scale+=term.norm();}
                if circuit.is_auxiliary(*target){
                    checks.push(Check::measured(format!("device_state:{}",circuit.nodes[target.0]),current.norm(),options.current_absolute_a/reference+options.relative*scale,"1"));
                } else {
                    sums[target.0]+=current;scales[target.0]+=scale;
                    let s=0.5*node(&state,*target)*current.conj();power+=s;power_scale+=s.norm();
                }
            }
            continue;
        }
        let (p, n) = e.terminals();
        let v = node(&state, p) - node(&state, n);
        if let Element::Ltra {p2,n2,model,..}=e {
            let v2=node(&state,*p2)-node(&state,*n2);
            // This audits terminal accounting with the production line law;
            // independent model validation is supplied by external reference tests.
            let y=model.admittance(omega)?;
            let currents=[y[0]*v+y[1]*v2,y[1]*v+y[0]*v2];
            for (port,(positive,negative)) in [(p,n),(*p2,*n2)].into_iter().enumerate() {
                let i=currents[port];
                sums[positive.0]+=i;
                sums[negative.0]-=i;
                scales[positive.0]+=i.norm();
                scales[negative.0]+=i.norm();
                let s=(if port==0 {v}else{v2})*0.5*i.conj();
                power+=s;
                power_scale+=s.norm();
            }
            continue;
        }
        let current = match e {
            Element::MutualInductance{..}=>C::new(0.,0.),
            Element::Resistor { ohms, .. } => v / ohms,
            Element::Capacitor { farads, .. } => C::new(0., omega * farads) * v,
            Element::Current { id, amps, .. } => overrides
                .get(id.as_str())
                .copied()
                .unwrap_or(C::new(*amps, 0.)),
            Element::Vccs {
                cp, cn, siemens, ..
            } => siemens * (node(&state, *cp) - node(&state, *cn)),
            Element::Cccs {
                control_id, gain, ..
            } => gain * branch(circuit, &state, control_id)?,
            _ => branch(circuit, &state, e.id())?,
        };
        let expected = match e {
            Element::Voltage { id, volts, .. } => Some(
                overrides
                    .get(id.as_str())
                    .copied()
                    .unwrap_or(C::new(*volts, 0.)),
            ),
            Element::Inductor { henries, .. } => {
                let mut flux=*henries*current;
                for (first,second,m) in crate::mutual_inductance::pairs(circuit)? {
                    let other=if first==e.id(){second}else if second==e.id(){first}else{continue};
                    flux+=m*branch(circuit,&state,other)?;
                }
                Some(C::new(0.,omega)*flux)
            },
            Element::Vcvs { cp, cn, gain, .. } => {
                Some(gain * (node(&state, *cp) - node(&state, *cn)))
            }
            Element::Ccvs {
                control_id, ohms, ..
            } => Some(ohms * branch(circuit, &state, control_id)?),
            _ => None,
        };
        if let Some(expected) = expected {
            checks.push(Check::measured(
                format!("constraint:{}", e.id()),
                (v - expected).norm(),
                options.voltage_absolute_v + options.relative * (v.norm() + expected.norm()),
                "V",
            ));
        }
        sums[p.0] += current;
        sums[n.0] -= current;
        scales[p.0] += current.norm();
        scales[n.0] += current.norm();
        // Peak amplitudes require the half factor; conjugation preserves the
        // sign of reactive power (inductors positive, capacitors negative).
        let s = (v * 0.5) * current.conj();
        power += s;
        power_scale += s.norm();
    }
    for (i, sum) in sums.iter().enumerate() {
        if circuit.is_auxiliary(crate::ids::NodeId(i)){continue;}
        checks.push(Check::measured(
            format!("kcl:{}", circuit.nodes[i]),
            sum.norm(),
            options.current_absolute_a + options.relative * scales[i],
            "A",
        ));
    }
    let bound = options.power_absolute_w + options.relative * power_scale;
    checks.push(Check::measured("ac_power_real", power.re, bound, "W"));
    checks.push(Check::measured("ac_power_imag", power.im, bound, "var"));
    Ok(AuditReport { checks })
}
