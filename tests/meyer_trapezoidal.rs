//! Analytical constant-Cox history witnesses; no production residual is an oracle.
use circuit_simulator::{circuit::{Circuit,Element},compile::compile,ids::NodeId,
    mos1::Mos1Model,newton::{self,NewtonOptions},backend::DenseLu,
    audit::{self,AuditOptions,CheckStatus},configured::{TransientConfig,Method},
    sources::SourceOverride,waveform::{Point,Waveform},transient::Sample};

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
