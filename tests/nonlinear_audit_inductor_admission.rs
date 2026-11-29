//! Independent nonlinear trapezoidal inductor law and unavailable-model admission.
use circuit_simulator::{audit::{self,AuditOptions,AuditReport,CheckStatus},circuit::{Circuit,Element},
 configured::{Method,TransientConfig},ids::NodeId as N,mos1::Mos1Model,sources::SourceOverride,
 transient::Sample,waveform::{Point,Waveform}};

fn options()->AuditOptions {AuditOptions{voltage_absolute_v:1e-5,relative:1e-4,..Default::default()}}
fn inductor(common:f64,henries:f64,h:f64,voltage_error:f64)->AuditReport {
 let old_v=0.5;let new_v=2.5;let old_i=0.25;
 // Integrating a linear voltage ramp gives mean voltage 1.5 V. The deliberate
 // perturbation balances source currents while violating only the winding law.
 let new_i=old_i+(1.5+voltage_error)*h/henries;
 let diode=|v:f64|1e-6*(v/0.5).exp_m1();
 let circuit=Circuit{nodes:vec!["0".into(),"p".into(),"n".into()],elements:vec![
  Element::Voltage{id:"VP".into(),p:N(1),n:N(0),volts:common+old_v},
  Element::Voltage{id:"VN".into(),p:N(2),n:N(0),volts:common},
  Element::Inductor{id:"L".into(),p:N(1),n:N(2),henries},
  Element::Diode{id:"D".into(),p:N(1),n:N(2),saturation_amps:1e-6,thermal_volts:0.5}]};
 let before=Sample{time_s:0.,values:vec![common+old_v,common,-old_i-diode(old_v),old_i+diode(old_v),old_i]};
 let after=Sample{time_s:h,values:vec![common+new_v,common,-new_i-diode(new_v),new_i+diode(new_v),new_i]};
 let config=TransientConfig{stop_s:h,max_step_s:h,method:Method::Trapezoidal,
  sources:vec![SourceOverride{id:"VP".into(),waveform:Waveform::Pwl{points:vec![
   Point{time_s:0.,value:common+old_v},Point{time_s:h,value:common+new_v}]}}],..Default::default()};
 audit::configured_step(&circuit,&before,&after,&config,options()).unwrap()
}
fn kcl_passes(report:&AuditReport,count:usize)->bool {
 let checks:Vec<_>=report.checks.iter().filter(|c|c.id.starts_with("kcl:")).collect();
 checks.len()==count&&checks.iter().all(|c|c.status==CheckStatus::Passed&&c.unit=="A")
}
#[test]
fn nonlinear_winding_voltage_uses_the_physical_endpoint_current_difference() {
 for common in [0.5,-0.75] {
  let report=inductor(common,2.,0.5,0.);assert!(!report.has_failures());assert!(kcl_passes(&report,3));
  let checks:Vec<_>=report.checks.iter().filter(|c|c.id=="constraint:L").collect();
  assert_eq!(checks.len(),1,"replace the DC zero-voltage constraint, never duplicate it");
  let check=checks[0];assert_eq!(check.status,CheckStatus::Passed);assert_eq!(check.unit,"V");
  assert!(check.discrepancy.unwrap().abs()<1e-14);
  // Both physical voltage magnitudes are 1.5 V, independently fixing this SI bound.
  assert!((check.tolerance.unwrap()-(1e-5+3e-4)).abs()<1e-15);
  assert!(report.checks.iter().any(|c|c.id=="trap_energy_balance"&&c.status==CheckStatus::NotChecked));
 }
}
#[test]
fn a_balanced_source_current_cannot_hide_an_inconsistent_inductor_step() {
 for (error,status) in [(1e-4,CheckStatus::Passed),(1e-3,CheckStatus::Failed)] {
  let report=inductor(-0.75,2.,0.5,error);assert!(kcl_passes(&report,3));
  let check=report.checks.iter().find(|c|c.id=="constraint:L").unwrap();
  assert_eq!(check.status,status);assert!((check.discrepancy.unwrap()+error).abs()<1e-13);
  assert!((check.tolerance.unwrap()-(1e-5+1e-4*(3.+error))).abs()<1e-15);
 }
}
fn mos(oxides:&[f64])->circuit_simulator::error::SimResult<AuditReport> {
 let mut elements:Vec<_>=(1..=4).map(|n|Element::Voltage{id:format!("V{n}"),p:N(n),n:N(0),volts:0.}).collect();
 for (i,oxide) in oxides.iter().enumerate() {
  let model=Mos1Model{p_channel:false,oxide_farads:*oxide,threshold_volts:1.,beta_amps_per_volt_squared:2e-4,
   body_effect_sqrt_volts:0.,surface_potential_volts:0.6,channel_length_modulation_per_volt:0.};
  elements.push(Element::Mos1Channel{id:format!("M{i}"),p:N(1),n:N(3),gate:N(2),bulk:N(4),model});
 }
 let circuit=Circuit{nodes:["0","d","g","s","b"].map(str::to_owned).to_vec(),elements};
 let before=Sample{time_s:0.,values:vec![0.;8]};let after=Sample{time_s:1.,values:vec![0.;8]};
 audit::configured_step(&circuit,&before,&after,&TransientConfig{stop_s:1.,max_step_s:1.,method:Method::Trapezoidal,..Default::default()},AuditOptions::default())
}
#[test]
fn meyer_admission_does_not_turn_missing_charge_qualification_into_numeric_passes() {
 let supported=mos(&[0.]).unwrap();assert!(kcl_passes(&supported,5));
 assert!(!supported.checks.iter().any(|c|c.id=="independent_physical_audit"));
 for profile in [&[3e-9][..],&[0.,3e-9][..]] {
  let report=mos(profile).unwrap();assert_eq!(report.checks.len(),1);
  let check=&report.checks[0];assert_eq!(check.id,"independent_physical_audit");assert_eq!(check.status,CheckStatus::NotChecked);
  assert!(check.discrepancy.is_none()&&check.tolerance.is_none()&&check.reason.is_some());
 }
 for invalid in [-1e-9,f64::NAN] {assert!(mos(&[invalid]).is_err());}
}
#[test]
fn seeded_winding_and_time_scales_preserve_endpoint_kcl_and_voltage() {
 use proptest::{prelude::*,test_runner::{Config,RngSeed,TestRunner}};
 let config=Config{cases:64,rng_seed:RngSeed::Fixed(2026112909),failure_persistence:None,..Config::default()};
 TestRunner::new(config).run(&(-8_i32..9,-3_i32..4,-3_i32..2),|(shift,l_exp,h_exp)| {
  let report=inductor(f64::from(shift)/4.,2_f64.powi(l_exp),2_f64.powi(h_exp),0.);
  prop_assert!(!report.has_failures()&&kcl_passes(&report,3));
  let check=report.checks.iter().find(|c|c.id=="constraint:L").unwrap();
  prop_assert_eq!(check.status,CheckStatus::Passed);prop_assert!((check.tolerance.unwrap()-(1e-5+3e-4)).abs()<1e-15);Ok(())
 }).unwrap();
}
