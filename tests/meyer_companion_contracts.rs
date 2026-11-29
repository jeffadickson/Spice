//! Independent deep-accumulation Cox*delta(Vgb)/h and gate/bulk Jacobian checks.
use circuit_simulator::{circuit::{Circuit,Element},compile::compile,ids::NodeId,
    mos1::Mos1Model,newton};

fn model(p:bool,cox:f64)->Mos1Model {
    Mos1Model{p_channel:p,oxide_farads:cox,threshold_volts:if p{-0.75}else{0.75},
        beta_amps_per_volt_squared:1e-3,body_effect_sqrt_volts:0.,surface_potential_volts:0.5,
        channel_length_modulation_per_volt:0.}
}
fn circuit(p:bool,cox:f64)->Circuit {
    let mut elements=vec![Element::Mos1Channel{id:"M".into(),p:NodeId(1),gate:NodeId(2),n:NodeId(3),bulk:NodeId(4),model:model(p,cox)}];
    // Known unit conductances make the baseline Jacobian the identity. Driving
    // RHS by the trial voltages cancels them without evaluating production stamps.
    for node in 1..=4 {elements.push(Element::Resistor{id:format!("R{node}"),p:NodeId(node),n:NodeId(0),ohms:1.});}
    Circuit{nodes:vec!["0".into(),"d".into(),"g".into(),"s".into(),"b".into()],elements}
}
fn states(p:bool,origin:f64)->(Vec<f64>,Vec<f64>) {
    let polarity=if p{-1.}else{1.};let old=origin+0.125;let new=origin-0.125;
    // Body and source move together; Vgb goes -2.5 -> -2 V for NMOS,
    // mirrored for PMOS. Both points are deep accumulation and channel cutoff.
    ([old+1.,old-2.5,old,old].map(|v|polarity*v).to_vec(),
     [new+1.,new-2.,new,new].map(|v|polarity*v).to_vec())
}
fn check(p:bool,cox:f64,h:f64,origin:f64,stationary:bool) {
    let plan=compile(&circuit(p,cox)).unwrap();let (mut before,trial)=states(p,origin);
    if stationary {before=trial.clone();}
    let saved=before.clone();
    let actual=newton::linearize_backward_euler(&plan,&trial,&before,h,&trial).unwrap();
    let sign=if p{-1.}else{1.};let current=if stationary{0.}else{sign*cox*0.5/h};
    let conductance=cox/h;
    assert_eq!(actual.jacobian.n,4);assert_eq!(actual.jacobian.values.len(),16);
    for row in 0..4 {
        let expected=match row {1=>current,3=>-current,_=>0.};
        assert!((actual.residual[row]-expected).abs()<1e-12,"row{row}: {:?}",actual.residual);
        for col in 0..4 {
            let base=if row==col{1.}else{0.};
            let dynamic=match (row,col){(1,1)|(3,3)=>conductance,(1,3)|(3,1)=>-conductance,_=>0.};
            assert!((actual.jacobian.values[row*4+col]-(base+dynamic)).abs()<1e-12,"Jacobian {row},{col}");
        }
    }
    assert_eq!(before,saved,"accepted history must remain immutable");
    let dc=newton::linearize_with_rhs(&plan,&trial,&trial).unwrap();
    assert_eq!(dc.jacobian.n,4);assert_eq!(dc.jacobian.values.len(),16);
    assert!(dc.residual.iter().all(|x|*x==0.));
    for row in 0..4 {for col in 0..4 {assert_eq!(dc.jacobian.values[row*4+col],if row==col{1.}else{0.});}}
}
#[test]
fn accumulation_companion_preserves_polarity_body_motion_and_all_matrix_entries() {
    for p in [false,true] {check(p,0.125,0.25,0.875,false);}
}
#[test]
fn stationary_history_keeps_dynamic_conductance_while_zero_oxide_stays_static() {
    for p in [false,true] {check(p,0.125,0.25,-0.75,true);check(p,0.,0.25,0.875,false);}
}
#[test]
fn depletion_displacement_matches_an_independent_capacitance_integral() {
    let cox=0.125;let h=0.25;
    // Along Vbs=0 and Vgb=.5 -> .25, Cgb=Cox*(.75-Vgb)/.5.
    // Integrate that physical linear capacitance, not a production Q helper.
    let charge=|v:f64|cox/0.5*(0.75*v-0.5*v*v);
    let current=(charge(0.25)-charge(0.5))/h;
    for p in [false,true] {
        let sign=if p{-1.}else{1.};
        let before=[1.875,1.375,0.875,0.875].map(|v|sign*v);
        let trial=[1.75,1.,0.75,0.75].map(|v|sign*v);
        let plan=compile(&circuit(p,cox)).unwrap();
        let actual=newton::linearize_backward_euler(&plan,&trial,&before,h,&trial).unwrap();
        for row in 0..4 {
            let expected=match row {1=>sign*current,3=>-sign*current,_=>0.};
            assert!((actual.residual[row]-expected).abs()<1e-12);
        }
        assert!(actual.jacobian.values.iter().all(|v|v.is_finite()));
        // Do not pin a quasi-Newton approximation as an exact charge derivative.
        // Terminal-current conservation must hold for either valid derivative.
        for col in 0..4 {
            let sum:f64=(0..4).map(|row|actual.jacobian.values[row*4+col]).sum();
            assert!((sum-1.).abs()<1e-12);
        }
    }
}
#[test]
fn malformed_history_and_step_refuse_without_modifying_committed_values() {
    let plan=compile(&circuit(false,0.125)).unwrap();let (before,trial)=states(false,0.875);
    let saved=before.clone();
    for h in [0.,-0.25,f64::NAN] {assert!(newton::linearize_backward_euler(&plan,&trial,&before,h,&trial).is_err());}
    assert!(newton::linearize_backward_euler(&plan,&trial,&before[..3],0.25,&trial).is_err());
    assert_eq!(before,saved);
}
#[test]
fn dyadic_accumulation_profiles_preserve_charge_units_and_gauge_invariance() {
    use proptest::{prelude::*,test_runner::{Config,RngSeed,TestRunner}};
    let config=Config{cases:64,rng_seed:RngSeed::Fixed(2026112913),failure_persistence:None,..Default::default()};
    TestRunner::new(config).run(&(any::<bool>(),-6_i32..1,-4_i32..3,-8_i32..9),|(p,c,h,o)| {
        check(p,2_f64.powi(c),2_f64.powi(h),f64::from(o)/4.,false);Ok(())
    }).unwrap();
}
#[test]
fn public_transient_preserves_a_physically_initialized_accumulation_ramp() {
    use circuit_simulator::{api::{self,Analysis,Request},configured::{Method,TransientConfig},
        sources::SourceOverride,waveform::{Point,Waveform}};
    let cox=1e-9;let stop=1e-6;let current=cox*0.5/stop;
    for backend in ["lu","faer"] {
        let mut elements=vec![Element::Mos1Channel{id:"M".into(),p:NodeId(1),gate:NodeId(2),n:NodeId(3),bulk:NodeId(4),model:model(false,cox)}];
        for (node,id,volts) in [(1,"VD",1.75),(2,"VG",-1.75),(3,"VS",0.75),(4,"VB",0.75)] {
            elements.push(Element::Voltage{id:id.into(),p:NodeId(node),n:NodeId(0),volts});
        }
        let request=Request{schema_version:"1".into(),case_id:"accumulation-ramp".into(),backend:backend.into(),experiment:None,
            circuit:Circuit{nodes:vec!["0".into(),"d".into(),"g".into(),"s".into(),"b".into()],elements},
            analysis:Analysis::TransientConfigured{options:TransientConfig{stop_s:stop,max_step_s:stop/4.,max_steps:100,
                method:Method::BackwardEuler,initial_state:Some(vec![1.75,-1.75,0.75,0.75,0.,-current,0.,current]),
                sources:vec![SourceOverride{id:"VG".into(),waveform:Waveform::Pwl{points:vec![
                    Point{time_s:0.,value:-1.75},Point{time_s:stop,value:-1.25}]}}],..Default::default()}}};
        let result=api::run(&request).unwrap();assert!(result.complete&&!result.consistency.has_failures());
        assert_eq!(result.signals.len(),9);assert_eq!(result.signals[8].id,"i_channel(M)");
        for sample in &result.samples {
            // The ninth observable is channel conduction, not full drain current;
            // deep accumulation/cutoff makes that independent expected value zero.
            let expected=[1.75,-1.75+0.5*sample.time_s/stop,0.75,0.75,0.,-current,0.,current,0.];
            assert_eq!(sample.values.len(),expected.len());
            for (a,b) in sample.values.iter().zip(expected) {assert!((a-b).abs()<1e-10);}
        }
        assert_eq!(result.samples.last().unwrap().time_s,stop);
    }
}
