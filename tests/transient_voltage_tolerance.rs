//! Independent wire/runtime checks for the requested voltage convergence bound.
use circuit_simulator::{circuit::{Circuit,Element},ids::NodeId,configured::{TransientConfig,run},compile::compile,backend::DenseLu};

fn configuration(volts:f64)->TransientConfig {
    let mut wire=serde_json::to_value(TransientConfig{stop_s:1e-6,max_step_s:5e-7,..Default::default()}).unwrap();
    wire["voltage_absolute_tolerance"]=serde_json::json!(volts);
    serde_json::from_value(wire).expect("The typed transient wire must accept the voltage bound")
}

#[test]
fn requested_voltage_bound_reaches_initial_and_step_newton_without_relaxing_the_floor() {
    let circuit=Circuit{nodes:vec!["0".into(),"a".into()],elements:vec![
        Element::Voltage{id:"V".into(),p:NodeId(1),n:NodeId(0),volts:0.5},
        Element::Diode{id:"D".into(),p:NodeId(1),n:NodeId(0),saturation_amps:1e-9,thermal_volts:0.1},
    ]};
    let plan=compile(&circuit).unwrap();
    for (requested,effective) in [(1e-10,1e-10),(1e-3,1e-9)] {
        let config=configuration(requested);
        let result=run(&plan,&DenseLu,&config,&std::sync::atomic::AtomicBool::new(false)).unwrap();
        assert_eq!(result.report.effective_voltage_absolute_tolerance,effective);
        assert!(result.report.initial_newton.is_some());
        for sample in result.samples {assert!((sample.values[0]-0.5).abs()<1e-12);}
        assert_eq!(config.voltage_absolute_tolerance,Some(requested),"Do not overwrite authored policy with an effective bound");
    }
}

#[test]
fn zero_and_negative_voltage_bounds_are_invalid() {
    for volts in [0.,-1e-9,f64::NAN,f64::INFINITY,f64::NEG_INFINITY] {
        let mut config=configuration(1e-9);
        config.voltage_absolute_tolerance=Some(volts);
        assert!(config.validate().is_err());
    }
}

#[test]
fn authored_voltage_bound_refines_initial_newton_corrections() {
    // Choose the injection independently from the desired physical root. The
    // linear seed is deliberately outside the current residual bound, avoiding
    // a claim that VNTOL bounds true root error at an already-admissible seed.
    let root=0.4_f64; // Deliberately distinct from the 0.5-V Newton limiter.
    let ohms=1e9;
    let isat=1e-12;
    let thermal=0.25;
    let amps=root/ohms+isat*(root/thermal).exp_m1();
    let plan=compile(&Circuit{nodes:vec!["0".into(),"a".into()],elements:vec![
        Element::Resistor{id:"R".into(),p:NodeId(1),n:NodeId(0),ohms},
        Element::Current{id:"I".into(),p:NodeId(0),n:NodeId(1),amps},
        Element::Diode{id:"D".into(),p:NodeId(1),n:NodeId(0),saturation_amps:isat,thermal_volts:thermal},
    ]}).unwrap();
    let mut config=configuration(1e-10);
    config.initial_newton=Some(circuit_simulator::newton::NewtonOptions{
        voltage_absolute_tolerance:1e-2,..Default::default()
    });
    let result=run(&plan,&DenseLu,&config,&std::sync::atomic::AtomicBool::new(false)).unwrap();
    let mut loose=config.clone();
    loose.voltage_absolute_tolerance=None;
    let reference=run(&plan,&DenseLu,&loose,&std::sync::atomic::AtomicBool::new(false)).unwrap();
    assert!((result.samples[0].values[0]-root).abs()<1e-9);
    let strict=result.report.initial_newton.unwrap();
    let relaxed=reference.report.initial_newton.unwrap();
    assert!(strict.iterations>relaxed.iterations,
        "The tighter requested voltage criterion must refine this fixture's initial Newton correction: strict={strict:?}, relaxed={relaxed:?}");
}
