//! Analytical constant-Cox history witnesses; no production residual is an oracle.
use circuit_simulator::{circuit::{Circuit,Element},compile::compile,ids::NodeId,
    mos1::Mos1Model,newton::{self,NewtonOptions},backend::DenseLu,
    audit::{self,AuditOptions,CheckStatus},configured::{TransientConfig,Method},
    sources::SourceOverride,waveform::{Point,Waveform},transient::Sample};

/// Observe the existing proposal-policy event with a thread-local subscriber.
/// Accepted steps may be shorter for ordinary LTE, so they cannot prove that
/// the intrinsic-Meyer-specific proposal cap was (or was not) applied.
fn run_with_restart_events(request:&circuit_simulator::api::Request)
    ->(circuit_simulator::api::Manifest,Vec<(f64,f64)>) {
 use std::sync::{Arc,Mutex};
 use tracing_subscriber::{layer::{Context,SubscriberExt},Layer};
 struct Capture(Arc<Mutex<Vec<(f64,f64)>>>);
 impl<S:tracing::Subscriber> Layer<S> for Capture {
  fn on_event(&self,event:&tracing::Event<'_>,_:Context<'_,S>) {
   if event.metadata().target()!="circuit_simulator::configured" {return;}
   #[derive(Default)]
   struct Fields {message:bool,time:Option<f64>,step:Option<f64>}
   impl tracing::field::Visit for Fields {
    fn record_debug(&mut self,field:&tracing::field::Field,value:&dyn std::fmt::Debug) {
     if field.name()=="message" {self.message=format!("{value:?}").trim_matches('"')=="source_corner_restart_step_limited";}
    }
    fn record_str(&mut self,field:&tracing::field::Field,value:&str) {
     if field.name()=="message" {self.message=value=="source_corner_restart_step_limited";}
    }
    fn record_f64(&mut self,field:&tracing::field::Field,value:f64) {
     match field.name() {"time_s"=>self.time=Some(value),"next_step_s"=>self.step=Some(value),_=>{}}
    }
   }
   let mut fields=Fields::default();event.record(&mut fields);
   if fields.message {self.0.lock().unwrap().push((fields.time.expect("restart event time"),fields.step.expect("restart proposal")));}
  }
 }
 let events=Arc::new(Mutex::new(Vec::new()));
 let subscriber=tracing_subscriber::registry().with(Capture(events.clone()));
 let result=tracing::subscriber::with_default(subscriber,||circuit_simulator::api::run(request)).unwrap();
 let recorded=events.lock().unwrap().clone();
 (result,recorded)
}

fn witness(pmos:bool)->(Circuit,Vec<f64>,Vec<f64>,TransientConfig,f64) {
    let sign=if pmos{-1.}else{1.};let cox=0.125;let h=0.5;
    let old=[1.125,-2.375,0.125,0.125].map(|v|sign*v);
    let new=[0.875,-2.125,-0.125,-0.125].map(|v|sign*v);
    // Both points are deep accumulation. Vgb changes by sign*0.5V,
    // despite simultaneous gate/bulk common-mode motion. Cox is constant.
    let prior_current=sign*0.03;
    let next_current=2.*cox*sign*0.5/h-prior_current;
    let model=Mos1Model{p_channel:pmos,oxide_farads:cox,threshold_volts:sign*0.75,
        beta_amps_per_volt_squared:1e-3,body_effect_sqrt_volts:0.,
        surface_potential_volts:0.5,channel_length_modulation_per_volt:0.};
    let mut elements=vec![Element::Mos1Channel{id:"M".into(),p:NodeId(1),gate:NodeId(2),n:NodeId(3),bulk:NodeId(4),model}];
    let mut sources=vec![];
    for (index,id) in ["VD","VG","VS","VB"].into_iter().enumerate() {
        elements.push(Element::Voltage{id:id.into(),p:NodeId(index+1),n:NodeId(0),volts:old[index]});
        sources.push(SourceOverride{id:id.into(),waveform:Waveform::Pwl{points:vec![
            Point{time_s:0.,value:old[index]},Point{time_s:h,value:new[index]}]}});
    }
    let circuit=Circuit{nodes:vec!["0".into(),"d".into(),"g".into(),"s".into(),"b".into()],elements};
    let mut before=old.to_vec();before.extend([0.,-prior_current,0.,prior_current]);
    let mut after=new.to_vec();after.extend([0.,-next_current,0.,next_current]);
    (circuit,before,after,TransientConfig{stop_s:h,max_step_s:h,method:Method::Trapezoidal,sources,..Default::default()},next_current)
}

#[test]
fn direct_meyer_trap_retains_previous_current_and_both_terminal_voltages() {
    for p in [false,true] {
        let (c,before,expected,cfg,current)=witness(p);let plan=compile(&c).unwrap();
        let mut rhs=plan.rhs().to_vec();for (i,id) in ["VD","VG","VS","VB"].into_iter().enumerate(){rhs[plan.branch_index(id).unwrap()]=expected[i];}
        let saved=before.clone();
        let (actual,_)=newton::solve_trapezoidal_step(&plan,&DenseLu,NewtonOptions::default(),&before,cfg.stop_s,&rhs,plan.rhs()).expect("Qualified constant-Cox history must execute");
        for (a,b) in actual.iter().zip(&expected){assert!((a-b).abs()<1e-12,"{actual:?} != {expected:?}");}
        assert!((actual[5]+current).abs()<1e-12);assert_eq!(before,saved);
    }
}

#[test]
fn independent_audit_accepts_analytic_charge_and_rejects_corrupt_gate_current() {
    for p in [false,true] {
        let (c,before,after,cfg,_)=witness(p);
        let initial=Sample{time_s:0.,values:before};let final_state=Sample{time_s:cfg.stop_s,values:after};
        let good=audit::configured_step(&c,&initial,&final_state,&cfg,AuditOptions::default()).unwrap();
        assert!(!good.has_failures(),"{:?}",good.checks);
        assert_eq!(good.checks.iter().filter(|c|c.id.starts_with("kcl:")&&c.status==CheckStatus::Passed).count(),5,"Non-vacuous terminal KCL including ground required");
        let mut wrong=final_state.clone();wrong.values[5]+=0.005;
        let bad=audit::configured_step(&c,&initial,&wrong,&cfg,AuditOptions::default()).unwrap();
        assert!(bad.has_failures(),"Corrupt terminal current must not be hidden by unavailable audit");
        assert!(bad.checks.iter().any(|c|c.id=="trap_energy_balance"&&c.status==CheckStatus::NotChecked));
    }
}

#[test]
fn public_configured_trap_audits_every_accumulation_ramp_endpoint() {
    use circuit_simulator::api::{self,Request,Analysis};
    for backend in ["lu","faer"] { for adaptive in [false,true] {
        let cox=1e-9;let stop=1e-6;let current=cox*0.5/stop;
        let mut c=witness(false).0;
        if let Element::Mos1Channel{model,..}=&mut c.elements[0]{model.oxide_farads=cox;}
        for (index,value) in [1.75,-1.75,0.75,0.75].into_iter().enumerate(){if let Element::Voltage{volts,..}=&mut c.elements[index+1]{*volts=value;}}
        let mut config=TransientConfig{stop_s:stop,max_step_s:stop/4.,max_steps:100,method:Method::Trapezoidal,
            initial_state:Some(vec![1.75,-1.75,0.75,0.75,0.,-current,0.,current]),
            sources:vec![SourceOverride{id:"VG".into(),waveform:Waveform::Pwl{points:vec![Point{time_s:0.,value:-1.75},Point{time_s:stop,value:-1.25}]}}],..Default::default()};
        if adaptive {
            config.adaptive=Some(circuit_simulator::adaptive::AdaptiveOptions{relative:1e-3,current_relative:None,
                voltage_absolute:1e-9,current_absolute:1e-12,min_step_s:stop/1024.,max_attempts:256});
            config.retain_adaptive_midpoints=true;
        }
        let request=Request{schema_version:"1".into(),case_id:"meyer-trap".into(),backend:backend.into(),experiment:None,
            circuit:c,analysis:Analysis::TransientConfigured{options:config}};
        let result=api::run(&request).unwrap();
        assert!(result.complete&&!result.consistency.has_failures());
        assert!(!result.consistency.checks.iter().any(|c|c.id=="independent_physical_audit"&&c.status==CheckStatus::NotChecked));
        assert_eq!(result.signals[8].id,"i_channel(M)");
        if adaptive {assert!(result.integration.as_ref().unwrap().retained_midpoints>0);}
        for sample in &result.samples {
            let expected=[1.75,-1.75+0.5*sample.time_s/stop,0.75,0.75,0.,-current,0.,current,0.];
            for (a,b) in sample.values.iter().zip(expected){assert!((a-b).abs()<1e-10,"{backend}: {:?}",sample.values);}
        }
    }}
}

#[test]
fn scaled_charge_histories_preserve_the_analytic_trapezoidal_current() {
    use proptest::{prelude::*,test_runner::{Config,RngSeed,TestRunner}};
    let cfg=Config{cases:16,rng_seed:RngSeed::Fixed(2026113008),failure_persistence:None,..Default::default()};
    TestRunner::new(cfg).run(&(any::<bool>(),-4_i32..4),|(p,power)|{
        let (mut c,mut before,mut expected,config,_)=witness(p);let scale=2_f64.powi(power);
        if let Element::Mos1Channel{model,..}=&mut c.elements[0]{model.oxide_farads*=scale;}
        for value in before.iter_mut().skip(4){*value*=scale;}
        for value in expected.iter_mut().skip(4){*value*=scale;}
        let plan=compile(&c).unwrap();let mut rhs=plan.rhs().to_vec();
        for (i,id) in ["VD","VG","VS","VB"].into_iter().enumerate(){rhs[plan.branch_index(id).unwrap()]=expected[i];}
        let (actual,_)=newton::solve_trapezoidal_step(&plan,&DenseLu,Default::default(),&before,config.stop_s,&rhs,plan.rhs()).unwrap();
        for (a,b) in actual.iter().zip(&expected){prop_assert!((a-b).abs()<1e-11);}
        let report=audit::configured_step(&c,&Sample{time_s:0.,values:before},&Sample{time_s:config.stop_s,values:actual},&config,Default::default()).unwrap();
        prop_assert!(!report.has_failures());Ok(())
    }).unwrap();
}
/// Unequal triode endpoint capacitances are rational analytical values; this
/// challenges both nonzero gate branches without calling the model as oracle.
#[test]
fn triode_history_integrates_unequal_gs_and_gd_capacitances() {
 for pmos in [false,true] {
  let sign=if pmos{-1.}else{1.};
  let (mut c,_,_,mut cfg,_)=witness(pmos);
  let old=[0.25,1.75,0.,0.].map(|v|sign*v);
  let new=[1.,2.75,0.,0.].map(|v|sign*v);
  for (i,value) in old.iter().enumerate(){if let Element::Voltage{volts,..}=&mut c.elements[i+1]{*volts=*value;}}
  cfg.sources=["VD","VG","VS","VB"].into_iter().enumerate().map(|(i,id)|SourceOverride{id:id.into(),waveform:Waveform::Pwl{points:vec![Point{time_s:0.,value:old[i]},Point{time_s:0.5,value:new[i]}]}}).collect();
  let old_gs=sign*0.03;let old_gd=-sign*0.01;
  let next_gs=sign*(0.125*(80./147.+16./27.)/0.5-0.03);
  let next_gd=sign*(0.125*(22./49.+10./27.)*0.25/0.5+0.01);
  let state=|v:[f64;4],id:f64,gs:f64,gd:f64|{let mut x=v.to_vec();x.extend([-id+gd,-gs-gd,id+gs,0.]);x};
  let before=state(old,sign*0.001*(0.25-0.25*0.25/2.),old_gs,old_gd);
  let expected=state(new,sign*0.001*(2.-0.5),next_gs,next_gd);
  let plan=compile(&c).unwrap();let mut rhs=plan.rhs().to_vec();
  for (i,id) in ["VD","VG","VS","VB"].into_iter().enumerate(){rhs[plan.branch_index(id).unwrap()]=new[i];}
  let (actual,_)=newton::solve_trapezoidal_step(&plan,&DenseLu,Default::default(),&before,0.5,&rhs,plan.rhs()).unwrap();
  for (a,b) in actual.iter().zip(&expected){assert!((a-b).abs()<1e-11,"{actual:?} != {expected:?}");}
  let initial=Sample{time_s:0.,values:before};let accepted=Sample{time_s:0.5,values:expected};
  let report=audit::configured_step(&c,&initial,&accepted,&cfg,Default::default()).unwrap();
  assert!(!report.has_failures(),"{:?}",report.checks);
  let mut corrupt=accepted;corrupt.values[4]+=0.005;
  assert!(audit::configured_step(&c,&initial,&corrupt,&cfg,Default::default()).unwrap().has_failures());
 }
}
/// Physical charge depends on interval duration, never on absolute clock origin.
#[test]
fn translating_the_audit_clock_preserves_displacement_current() {
 for offset in [0.25,16.] {
  let (c,before,after,mut cfg,_)=witness(false);
  cfg.stop_s+=offset;
  for source in &mut cfg.sources {
   if let Waveform::Pwl{points}=&mut source.waveform {for point in points {point.time_s+=offset;}}
  }
  let report=audit::configured_step(&c,&Sample{time_s:offset,values:before},
   &Sample{time_s:offset+0.5,values:after},&cfg,Default::default()).unwrap();
  assert!(!report.has_failures(),"{:?}",report.checks);
  assert_eq!(report.checks.iter().filter(|c|c.id.starts_with("kcl:")&&c.status==CheckStatus::Passed).count(),5);
 }
}

fn corner_request(backend:&str,method:Method)->circuit_simulator::api::Request {
 use circuit_simulator::{api::{Request,Analysis},adaptive::AdaptiveOptions};
 let mut c=witness(false).0;
 if let Element::Mos1Channel{model,..}=&mut c.elements[0]{model.oxide_farads=1e-12;}
 for (i,v) in [0.,-3.,0.,0.].into_iter().enumerate(){if let Element::Voltage{volts,..}=&mut c.elements[i+1]{*volts=v;}}
 let options=TransientConfig{stop_s:4e-9,max_step_s:1e-9,max_steps:500,method,
  initial_state:Some(vec![0.,-3.,0.,0.,0.,0.,0.,0.]),
  sources:vec![SourceOverride{id:"VG".into(),waveform:Waveform::Pwl{points:vec![
   Point{time_s:0.,value:-3.},Point{time_s:1e-9,value:-3.},
   Point{time_s:3e-9,value:-2.},Point{time_s:4e-9,value:-2.}]}}],
  adaptive:Some(AdaptiveOptions{relative:1e-3,current_relative:None,voltage_absolute:1e-9,
   current_absolute:1e-12,min_step_s:1e-15,max_attempts:1000}),
  retain_adaptive_midpoints:true,..Default::default()};
 Request{schema_version:"1".into(),case_id:"meyer-source-corner".into(),backend:backend.into(),experiment:None,
  circuit:c,analysis:Analysis::TransientConfigured{options}}
}

/// The query times are authored analytical witnesses, never oracle grid inputs.
/// C*dV/dt is zero before/after the ramp and 0.5 mA on its interior.
#[test]
fn adaptive_trap_resolves_current_immediately_after_a_source_slope_corner() {
 for backend in ["lu","faer"] {
  let (result,events)=run_with_restart_events(&corner_request(backend,Method::Trapezoidal));
  assert!(result.complete&&!result.consistency.has_failures());
  assert!(events.iter().any(|(time,step)|*time==1e-9&&step.is_finite()&&*step>0.),"Intrinsic storage must exercise the observed proposal cap");
  for (t,expected) in [(0.99e-9,0.),(1.01e-9,-0.0005),(2e-9,-0.0005),(3.01e-9,0.)] {
   let pair=result.samples.windows(2).find(|pair|pair[0].time_s<=t&&t<=pair[1].time_s).unwrap();
   let ratio=(t-pair[0].time_s)/(pair[1].time_s-pair[0].time_s);
   let actual=pair[0].values[5]+ratio*(pair[1].values[5]-pair[0].values[5]);
   assert!((actual-expected).abs()<1e-9,"{backend}, t={t:e}, actual={actual:e}, expected={expected:e}");
  }
  let first=result.samples.iter().find(|s|s.time_s>1e-9).unwrap();
  assert!(first.time_s-1e-9<=2.501e-12,"A physical restart interval must establish outgoing current before ordinary growth");
  let outgoing_end=*result.integration.as_ref().unwrap().backward_euler_restarts.iter().filter(|t|**t>1e-9).nth(1).unwrap();
  assert!(outgoing_end-1e-9<=5.001e-12,"Check the whole physical step, not just its published midpoint");
 }
}

#[test]
fn conservative_trap_restart_does_not_change_backward_euler_grid_policy() {
 let result=circuit_simulator::api::run(&corner_request("lu",Method::BackwardEuler)).unwrap();
 assert!(result.complete&&!result.consistency.has_failures());
 let first=result.samples.iter().find(|s|s.time_s>1e-9).unwrap();
 assert!(first.time_s-1e-9>=0.25e-9);
 assert!(result.integration.unwrap().backward_euler_restarts.is_empty());
}

#[test]
fn restart_resolution_preserves_dyadic_time_and_charge_scaling() {
 use circuit_simulator::api::Analysis;
 use proptest::{prelude::*,test_runner::{Config,RngSeed,TestRunner}};
 let config=Config{cases:8,rng_seed:RngSeed::Fixed(2026113011),failure_persistence:None,..Config::default()};
 TestRunner::new(config).run(&(-4_i32..5,any::<bool>()),|(power,pmos)|{
  let scale=2_f64.powi(power);let sign=if pmos{-1.}else{1.};
  let mut request=corner_request("lu",Method::Trapezoidal);
  for element in &mut request.circuit.elements {
   match element {
    Element::Voltage{volts,..}=>*volts*=sign,
    Element::Mos1Channel{model,..}=>{model.oxide_farads*=scale;model.p_channel=pmos;model.threshold_volts*=sign;},
    _=>{}
   }
  }
  if let Analysis::TransientConfigured{options}=&mut request.analysis {
   options.stop_s*=scale;options.max_step_s*=scale;
   options.adaptive.as_mut().unwrap().min_step_s*=scale;
   for value in options.initial_state.as_mut().unwrap(){*value*=sign;}
   for source in &mut options.sources {if let Waveform::Pwl{points}=&mut source.waveform {
    for point in points {point.time_s*=scale;point.value*=sign;}
   }}
  }
  let result=circuit_simulator::api::run(&request).unwrap();prop_assert!(!result.consistency.has_failures());
  let t=1.01e-9*scale;let pair=result.samples.windows(2).find(|p|p[0].time_s<=t&&t<=p[1].time_s).unwrap();
  let ratio=(t-pair[0].time_s)/(pair[1].time_s-pair[0].time_s);
  let actual=pair[0].values[5]+ratio*(pair[1].values[5]-pair[0].values[5]);
  prop_assert!((actual+sign*0.0005).abs()<1e-9);Ok(())
 }).unwrap();
}

#[test]
fn restart_step_respects_an_authored_minimum_even_when_output_resolution_remains_open() {
 use circuit_simulator::api::Analysis;
 let mut request=corner_request("lu",Method::Trapezoidal);
 if let Analysis::TransientConfigured{options}=&mut request.analysis {
  options.adaptive.as_mut().unwrap().min_step_s=0.25e-9;
 }
 let result=circuit_simulator::api::run(&request).unwrap();assert!(!result.consistency.has_failures());
 let first=result.samples.iter().find(|s|s.time_s>1e-9).unwrap();
 // The published fine midpoint is half of the admitted whole interval.
 assert!(first.time_s-1e-9>=0.124999e-9);
}

#[test]
fn adaptive_restart_cap_does_not_add_points_to_fixed_trapezoidal_policy() {
 use circuit_simulator::api::Analysis;
 let mut request=corner_request("lu",Method::Trapezoidal);
 if let Analysis::TransientConfigured{options}=&mut request.analysis {options.adaptive=None;options.retain_adaptive_midpoints=false;}
 let result=circuit_simulator::api::run(&request).unwrap();assert!(!result.consistency.has_failures());
 assert_eq!(result.samples.len(),5);
}

/// One provider lifetime in this filtered native test; no hidden CPU fallback.
#[cfg(feature="intel-opencl")]
#[test]
fn intel_source_corner_circuit_matches_the_analytical_outgoing_current() {
 let result=circuit_simulator::api::run(&corner_request("intel",Method::Trapezoidal)).unwrap();
 assert!(result.complete&&!result.consistency.has_failures());
 let t=1.01e-9;let pair=result.samples.windows(2).find(|p|p[0].time_s<=t&&t<=p[1].time_s).unwrap();
 let ratio=(t-pair[0].time_s)/(pair[1].time_s-pair[0].time_s);
 let current=pair[0].values[5]+ratio*(pair[1].values[5]-pair[0].values[5]);
 assert!((current+0.0005).abs()<1e-9);
 assert!(result.backend.gpu);
}

#[test]
fn restart_cap_excludes_linear_and_zero_intrinsic_charge_profiles() {
 use circuit_simulator::api::Analysis;
 for nonlinear in [false,true] {
  let mut request=corner_request("lu",Method::Trapezoidal);
  let cap=Element::Capacitor{id:"C".into(),p:NodeId(2),n:NodeId(4),farads:1e-12};
  if nonlinear {
   if let Element::Mos1Channel{model,..}=&mut request.circuit.elements[0]{model.oxide_farads=0.;}
   request.circuit.elements.push(cap);
  } else {request.circuit.elements[0]=cap;}
  if let Analysis::TransientConfigured{options}=&mut request.analysis {options.linear_trapezoidal_restarts=true;}
  let (result,events)=run_with_restart_events(&request);assert!(!result.consistency.has_failures());
  assert!(events.is_empty(),"The intrinsic-Meyer cap must exclude linear and zero-intrinsic storage");
 }
}
