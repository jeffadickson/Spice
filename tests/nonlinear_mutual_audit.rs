//! Coupled flux is unchanged by adding a parallel nonlinear conduction path.
use circuit_simulator::{audit::{self,AuditOptions,AuditReport,CheckStatus},circuit::{Circuit,Element},
 configured::{Method,TransientConfig},ids::NodeId as N,transient::Sample};

fn fixture(terms:&[(f64,bool)],self_only:bool,diode:bool,l:f64,h:f64)->(Circuit,Sample,Sample,TransientConfig) {
 let total_k: f64=terms.iter().map(|t|t.0).sum();
 // Equal windings give M=k*L analytically; no production pair/charge helper
 // supplies this independent expected flux. All initial currents are explicit.
 let m=total_k*l;let (i10,i11,i20,i21)=(0.25,0.75,0.5,0.75);
 let (v1,v2)=if self_only {(l*(i11-i10)/h,l*(i21-i20)/h)}
  else {((l*(i11-i10)+m*(i21-i20))/h,(l*(i21-i20)+m*(i11-i10))/h)};
 let conduction=if diode {1e-6*v1.exp_m1()}else{0.};
 let mut elements=vec![
  Element::Voltage{id:"VA".into(),p:N(1),n:N(0),volts:v1},
  Element::Voltage{id:"VB".into(),p:N(2),n:N(0),volts:v2},
  Element::Inductor{id:"L1".into(),p:N(1),n:N(0),henries:l},
  Element::Inductor{id:"L2".into(),p:N(2),n:N(0),henries:l}];
 for (index,(k,swapped)) in terms.iter().enumerate() {
  let (first,second)=if *swapped {("L2","L1")}else{("L1","L2")};
  elements.push(Element::MutualInductance{id:format!("K{index}"),p:N(0),n:N(0),first:first.into(),second:second.into(),coefficient:*k});
 }
 if diode {elements.push(Element::Diode{id:"D".into(),p:N(1),n:N(0),saturation_amps:1e-6,thermal_volts:1.});}
 let state=|time_s:f64,i1:f64,i2:f64|Sample{time_s,values:vec![v1,v2,-i1-conduction,-i2,i1,i2]};
 (Circuit{nodes:vec!["0".into(),"a".into(),"b".into()],elements},state(0.,i10,i20),state(h,i11,i21),
  TransientConfig{stop_s:h,max_step_s:h,method:Method::Trapezoidal,..Default::default()})
}
fn report(terms:&[(f64,bool)],self_only:bool,diode:bool,l:f64,h:f64)->AuditReport {
 let (c,b,a,config)=fixture(terms,self_only,diode,l,h);
 audit::configured_step(&c,&b,&a,&config,AuditOptions::default()).unwrap()
}
fn assert_kcl(report:&AuditReport) {
 let kcl:Vec<_>=report.checks.iter().filter(|c|c.id.starts_with("kcl:")).collect();
 assert_eq!(kcl.len(),3);assert!(kcl.iter().all(|c|c.status==CheckStatus::Passed));
}
#[test]
fn physically_correct_coupled_flux_is_checked_on_both_linear_and_nonlinear_paths() {
 for k in [-0.75,0.,0.5,0.75] {for diode in [false,true] {
  let r=report(&[(k,false)],false,diode,2.,0.5);assert_kcl(&r);
  for id in ["constraint:L1","constraint:L2"] {
   let check=r.checks.iter().find(|c|c.id==id).unwrap();
   assert_eq!(check.status,CheckStatus::Passed,"k={k},diode={diode}: {check:?}");
   assert_eq!(check.unit,"V");assert!(check.discrepancy.unwrap().abs()<1e-12);
  }
  assert!(!r.has_failures());
  if diode {assert!(r.checks.iter().any(|c|c.id=="trap_energy_balance"&&c.status==CheckStatus::NotChecked));}
 }}
}
#[test]
fn self_only_voltage_cannot_pass_as_the_coupled_winding_law() {
 let r=report(&[(0.5,false)],true,true,2.,0.5);assert_kcl(&r);
 assert!(r.has_failures(),"balanced KCL does not establish the coupled voltage law");
 for (id,expected) in [("constraint:L1",-0.5),("constraint:L2",-1.)] {
  let check=r.checks.iter().find(|c|c.id==id).unwrap();assert_eq!(check.status,CheckStatus::Failed);
  assert!((check.discrepancy.unwrap()-expected).abs()<1e-12);
 }
}
#[test]
fn additive_relations_and_swapped_partner_order_preserve_flux() {
 let r=report(&[(0.125,true),(0.375,false)],false,true,2.,0.5);assert_kcl(&r);assert!(!r.has_failures());
}
#[test]
fn dyadic_signed_coupling_and_time_scales_preserve_the_independent_law() {
 use proptest::{prelude::*,test_runner::{Config,RngSeed,TestRunner}};
 let config=Config{cases:64,rng_seed:RngSeed::Fixed(2026112910),failure_persistence:None,..Default::default()};
 TestRunner::new(config).run(&(-3_i32..4,-2_i32..3,-3_i32..4),|(l_exp,t_exp,k_num)| {
  let l=2_f64.powi(l_exp);let h=l*2_f64.powi(t_exp);let k=f64::from(k_num)/4.;
  let r=report(&[(k,true)],false,true,l,h);assert_kcl(&r);prop_assert!(!r.has_failures());Ok(())
 }).unwrap();
}

#[test]
fn configured_public_api_retains_the_coupled_current_ramp_on_both_cpu_providers() {
 use circuit_simulator::api::{self,Request,Analysis};
 for backend in ["lu","faer"] {
  let (circuit,before,_,mut options)=fixture(&[(0.5,false)],false,true,2.,0.5);
  options.max_step_s=0.025;options.initial_state=Some(before.values);
  let request=Request{schema_version:"1".into(),case_id:format!("nonlinear-mutual-{backend}"),circuit,
   analysis:Analysis::TransientConfigured{options},backend:backend.into(),experiment:None};
  let result=api::run(&request).unwrap();assert!(result.complete&&!result.consistency.has_failures());
  for sample in &result.samples {
   assert!((sample.values[4]-(0.25+sample.time_s)).abs()<1e-10);
   assert!((sample.values[5]-(0.5+0.5*sample.time_s)).abs()<1e-10);
  }
  assert_eq!(result.samples.last().unwrap().time_s,0.5);
 }
}
