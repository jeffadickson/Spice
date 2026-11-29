//! Independent Q=Cv and Shockley endpoint currents with nonzero terminal common mode.
use circuit_simulator::{audit::{self,AuditOptions,CheckStatus},circuit::{Circuit,Element},
    configured::{Method,TransientConfig},ids::NodeId as N,sources::SourceOverride,
    transient::Sample,waveform::{Point,Waveform}};

fn evidence(common:f64,farads:f64,h:f64,integrated:bool,corrupt:f64)->audit::AuditReport {
    let old_v=0.25;let new_v=0.75;let saturation=1e-6;let thermal=0.25;
    let displacement=farads*0.5/h;
    let diode=|v:f64|saturation*(v/thermal).exp_m1();
    let old_total=displacement+diode(old_v);let new_total=displacement+diode(new_v);
    let mut elements=vec![Element::Voltage{id:"VP".into(),p:N(1),n:N(0),volts:common+old_v},
        Element::Voltage{id:"VN".into(),p:N(2),n:N(0),volts:common}];
    if integrated {
        elements.push(Element::DiodeWithCapacitance{id:"D".into(),p:N(1),n:N(2),saturation_amps:saturation,thermal_volts:thermal,farads});
    } else {
        elements.push(Element::Capacitor{id:"C".into(),p:N(1),n:N(2),farads});
        elements.push(Element::Diode{id:"D".into(),p:N(1),n:N(2),saturation_amps:saturation,thermal_volts:thermal});
    }
    let circuit=Circuit{nodes:vec!["0".into(),"p".into(),"n".into()],elements};
    // Source branches are P-to-ground: VP supplies the physical junction
    // current; VN returns it. No missing current is silently set to zero.
    let before=Sample{time_s:0.,values:vec![common+old_v,common,-old_total,old_total]};
    let after=Sample{time_s:h,values:vec![common+new_v,common,-new_total+corrupt,new_total]};
    let config=TransientConfig{stop_s:h,max_step_s:h,method:Method::Trapezoidal,
        sources:vec![SourceOverride{id:"VP".into(),waveform:Waveform::Pwl{points:vec![
            Point{time_s:0.,value:common+old_v},Point{time_s:h,value:common+new_v}]}}],..Default::default()};
    audit::configured_step(&circuit,&before,&after,&config,AuditOptions::default()).unwrap()
}

fn checked_kcl(report:&audit::AuditReport)->bool {
    let checks:Vec<_>=report.checks.iter().filter(|c|c.id.starts_with("kcl:")).collect();
    checks.len()==3&&["kcl:0","kcl:p","kcl:n"].iter().all(|id|checks.iter().any(|c|c.id==*id&&c.status==CheckStatus::Passed&&c.unit=="A"&&c.discrepancy.is_some()&&c.tolerance.is_some()))
}

#[test]
fn separate_and_integrated_charge_preserve_differential_bias_and_endpoint_kcl() {
    for integrated in [false,true] {for common in [0.5,-1.] {
        let report=evidence(common,2.,0.5,integrated,0.);
        assert!(!report.has_failures());assert!(checked_kcl(&report));
        // Checked charge/KCL does not imply an available nonlinear energy proof.
        assert!(report.checks.iter().any(|c|c.id=="trap_energy_balance"&&c.status==CheckStatus::NotChecked));
    }}
}

#[test]
fn corrupted_source_current_is_rejected_for_both_storage_representations() {
    for integrated in [false,true] {
        let report=evidence(0.5,2.,0.5,integrated,0.125);
        assert!(report.has_failures());assert!(!checked_kcl(&report));
    }
}

#[test]
fn seeded_common_mode_and_charge_scales_obey_the_independent_endpoint_law() {
    use proptest::{prelude::*,test_runner::{Config,RngSeed,TestRunner}};
    let config=Config{cases:64,rng_seed:RngSeed::Fixed(2026112908),failure_persistence:None,..Config::default()};
    TestRunner::new(config).run(&(-8_i32..9,-3_i32..4,-3_i32..2),|(shift,c_exp,h_exp)| {
        let common=f64::from(shift)/4.;let c=2_f64.powi(c_exp);let h=2_f64.powi(h_exp);
        for integrated in [false,true] {
            let report=evidence(common,c,h,integrated,0.);
            prop_assert!(!report.has_failures()&&checked_kcl(&report));
        }
        Ok(())
    }).unwrap();
}
