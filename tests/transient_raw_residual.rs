//! Public configured-transient witnesses for an independent raw residual cap.
use circuit_simulator::{backend::DenseLu,circuit::{Circuit,Element},compile::compile,
    configured::{TransientConfig,Method,run},ids::NodeId,sources::SourceOverride,waveform::{Waveform,Point}};
use std::sync::atomic::AtomicBool;
use circuit_simulator::{linalg::{LinearSolver,Matrix},error::SimResult,adaptive::AdaptiveOptions};
use proptest::{prelude::*,test_runner::{Config,RngSeed,TestRunner}};

fn plan(diode:bool)->circuit_simulator::compile::CompiledCircuit {
    let mut elements=vec![Element::Resistor{id:"R".into(),p:NodeId(1),n:NodeId(0),ohms:1.},
        Element::Current{id:"I".into(),p:NodeId(0),n:NodeId(1),amps:0.}];
    if diode {elements.push(Element::Diode{id:"D".into(),p:NodeId(1),n:NodeId(0),saturation_amps:1e-100,thermal_volts:0.1});}
    compile(&Circuit{nodes:vec!["0".into(),"a".into()],elements}).unwrap()
}
fn options(bound:Option<f64>,method:Method)->TransientConfig {
    let cfg=TransientConfig{stop_s:1.,max_step_s:1.,method,
        sources:vec![SourceOverride{id:"I".into(),waveform:Waveform::Pwl{points:vec![Point{time_s:0.,value:0.},Point{time_s:1.,value:1e-13}]}}],
        ..Default::default()};
    let mut value=serde_json::to_value(cfg).unwrap();
    if let Some(bound)=bound {value["raw_residual_inf_tolerance"]=serde_json::json!(bound);}
    serde_json::from_value(value).expect("A raw residual bound must reach the runtime rather than be ignored/refused")
}
#[test]
fn tighter_raw_cap_forces_a_real_correction_below_the_existing_current_floor() {
    let plan=plan(true);
    for method in [Method::BackwardEuler,Method::Trapezoidal] {
        let loose=run(&plan,&DenseLu,&options(None,method),&AtomicBool::new(false)).unwrap();
        let cfg=options(Some(1e-14),method);
        let strict=run(&plan,&DenseLu,&cfg,&AtomicBool::new(false)).unwrap();
        assert_eq!(strict.report.effective_raw_residual_inf_tolerance,Some(1e-14));
        assert_eq!(loose.samples[0].values,strict.samples[0].values,"The transient bound must not change initial bias");
        let volts=strict.samples.last().unwrap().values[0];
        assert!((volts-1e-13).abs()<1e-14,"Independent one-ohm load balance requires a correction: {method:?}, got {volts:e}");
        assert!(loose.samples.last().unwrap().values[0].abs()<1e-14,"Control must isolate raw policy from existing floors");
    }
}

// A deliberately rounded finite candidate passes the unchanged linear
// backward-error/physical floors. Only the tighter authored raw cap rejects it.
struct Rounded(std::sync::atomic::AtomicUsize);
impl LinearSolver for Rounded {
    fn name(&self)->&'static str {"controlled_roundoff_witness"}
    fn solve(&self,matrix:&Matrix,rhs:&[f64])->SimResult<Vec<f64>> {
        let mut values=DenseLu.solve(matrix,rhs)?;
        if self.0.fetch_add(1,std::sync::atomic::Ordering::Relaxed)>0 {values[0]=values[0].next_up();}
        Ok(values)
    }
}
#[test]
fn linear_raw_failure_and_adaptive_retries_never_publish_a_bad_candidate() {
    let plan=compile(&Circuit{nodes:vec!["0".into(),"a".into()],elements:vec![
        Element::Voltage{id:"V".into(),p:NodeId(1),n:NodeId(0),volts:1.},
        Element::Resistor{id:"R".into(),p:NodeId(1),n:NodeId(0),ohms:1.},
    ]}).unwrap();
    for method in [Method::BackwardEuler,Method::Trapezoidal] {for adaptive in [false,true] {
        let mut cfg=TransientConfig{stop_s:1.,max_step_s:1.,method,..Default::default()};
        if adaptive {cfg.adaptive=Some(AdaptiveOptions{relative:1e-3,current_relative:None,voltage_absolute:1e-9,
            current_absolute:1e-12,min_step_s:0.125,max_attempts:20});}
        let solver=Rounded(std::sync::atomic::AtomicUsize::new(0));
        assert!(run(&plan,&solver,&cfg,&AtomicBool::new(false)).is_ok(),"Control must pass all prior guards");
        cfg.raw_residual_inf_tolerance=Some(1e-17);
        let solver=Rounded(std::sync::atomic::AtomicUsize::new(0));
        let mut observed=Vec::new();
        let error=circuit_simulator::configured::run_observed(&plan,&solver,&cfg,&AtomicBool::new(false),|s|{observed.push(s.time_s);Ok(())}).err().expect("A capped bad candidate must fail");
        assert_eq!(error.code,circuit_simulator::error::ErrorCode::NumericalFailure);
        assert!(error.message.contains("raw residual"),"{error}");
        assert_eq!(observed,vec![0.],"No violating endpoint or midpoint may escape");
        assert!(solver.0.load(std::sync::atomic::Ordering::Relaxed)>=2);
    }}
}
#[test]
fn adaptive_nonlinear_half_steps_satisfy_independent_load_balance() {
    let config=Config{cases:8,rng_seed:RngSeed::Fixed(2026113004),failure_persistence:None,..Default::default()};
    TestRunner::new(config).run(&(5_u32..10,any::<bool>()),|(amplitude,trap)| {
        let mut cfg=options(Some(1e-15),if trap{Method::Trapezoidal}else{Method::BackwardEuler});
        cfg.max_step_s=0.5;cfg.adaptive=Some(AdaptiveOptions{relative:1e-3,current_relative:None,voltage_absolute:1e-9,
            current_absolute:1e-12,min_step_s:1e-6,max_attempts:100});
        cfg.retain_adaptive_midpoints=true;
        let amps=f64::from(amplitude)*1e-14;
        cfg.sources[0].waveform=Waveform::Pwl{points:vec![Point{time_s:0.,value:0.},Point{time_s:1.,value:amps}]};
        let result=run(&plan(true),&DenseLu,&cfg,&AtomicBool::new(false)).unwrap();
        for sample in result.samples.iter().chain(result.midpoint_history.iter().flatten()) {prop_assert!((sample.values[0]-amps*sample.time_s).abs()<1e-15);}
        prop_assert!(result.report.retained_midpoints>0);
        Ok(())
    }).unwrap();
}
#[test]
fn raw_cap_validation_is_independent_of_other_valid_settings() {
    for bound in [0.,-1.,f64::NAN,f64::INFINITY,f64::NEG_INFINITY] {
        let mut cfg=options(Some(1e-14),Method::BackwardEuler);
        // serde JSON intentionally cannot encode these nonfinite values.
        cfg.raw_residual_inf_tolerance=Some(bound);
        assert!(cfg.validate().is_err(),"{bound}");
    }
}
#[test]
fn linear_explicit_grid_keeps_its_requested_coordinates_with_a_raw_cap() {
    let mut cfg=options(Some(1e-14),Method::BackwardEuler);
    cfg.accepted_times_s=Some(vec![0.,0.5,1.]);
    let result=run(&plan(false),&DenseLu,&cfg,&AtomicBool::new(false)).unwrap();
    assert_eq!(result.samples.iter().map(|s|s.time_s).collect::<Vec<_>>(),vec![0.,0.5,1.]);
    assert!((result.samples[2].values[0]-1e-13).abs()<1e-26);
}

#[test]
fn raw_cap_survives_trapezoidal_source_corner_restarts() {
    for nonlinear in [false,true] {
        let mut cfg=options(Some(1e-14),Method::Trapezoidal);
        cfg.max_step_s=0.1;
        cfg.linear_trapezoidal_restarts=true;
        // Tiny positive storage activates the linear restart route without
        // masking the independent one-ohm load balance at this time scale.
        let mut elements=vec![Element::Resistor{id:"R".into(),p:NodeId(1),n:NodeId(0),ohms:1.},
            Element::Current{id:"I".into(),p:NodeId(0),n:NodeId(1),amps:0.},
            Element::Capacitor{id:"C".into(),p:NodeId(1),n:NodeId(0),farads:1e-30}];
        if nonlinear {elements.push(Element::Diode{id:"D".into(),p:NodeId(1),n:NodeId(0),saturation_amps:1e-100,thermal_volts:0.1});}
        let corner_plan=compile(&Circuit{nodes:vec!["0".into(),"a".into()],elements}).unwrap();
        cfg.sources[0].waveform=Waveform::Pwl{points:vec![
            Point{time_s:0.,value:0.},Point{time_s:0.5,value:1e-13},Point{time_s:1.,value:1e-13}]};
        let result=run(&corner_plan,&DenseLu,&cfg,&AtomicBool::new(false)).unwrap();
        assert!(result.report.backward_euler_restarts.iter().any(|t|*t>0.5&&*t<0.71),"Witness must restart after the interior source corner, beyond initialization");
        for sample in &result.samples {
            let expected=1e-13*(2.*sample.time_s).min(1.);
            assert!((sample.values[0]-expected).abs()<1e-14,"Independent one-ohm balance at restart");
        }
        assert_eq!(result.report.effective_raw_residual_inf_tolerance,Some(1e-14));
    }
}
