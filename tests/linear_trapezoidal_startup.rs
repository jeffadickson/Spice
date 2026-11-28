use circuit_simulator::{
    adaptive::AdaptiveOptions,
    api::{self,Analysis,Request},
    audit::CheckStatus,
    backend::DenseLu,
    compile::compile,
    configured::{self,Method,TransientConfig},
    netlist::parse,
    sources::SourceOverride,
    waveform::{Point,Waveform},
};

fn options(points: Vec<Point>, adaptive: bool) -> TransientConfig {
    let base=TransientConfig {
        stop_s:0.001,max_step_s:0.0001,max_steps:128,method:Method::Trapezoidal,
        sources:vec![SourceOverride{id:"I1".into(),waveform:Waveform::Pwl{points}}],
        adaptive:adaptive.then_some(AdaptiveOptions {relative:1e-6,current_relative:None,
            voltage_absolute:1e-9,current_absolute:1e-12,min_step_s:1e-10,max_attempts:4096}),
        ..Default::default()
    };
    // Exercise the public wire option, including its default-off compatibility
    // contract, instead of reaching into private integration state.
    let mut wire=serde_json::to_value(base).unwrap();
    wire["linear_trapezoidal_restarts"]=serde_json::json!(true);
    serde_json::from_value(wire).expect("SPICE-compatible linear restart option")
}

#[test]
fn adaptive_current_driven_coil_establishes_its_right_hand_derivative_without_a_step_floor_failure() {
    let plan=compile(&parse("title: Current ramp\nI1 0 a 0\nL1 a 0 10m\n.end\n").unwrap()).unwrap();
    let config=options(vec![Point{time_s:0.,value:0.},Point{time_s:0.001,value:0.01}],true);
    let result=configured::run(&plan,&DenseLu,&config,&false.into()).unwrap();
    // L*dI/dt=.01H*10A/s=.1V at every positive time. This also
    // challenges accidental reuse of a BE factor for the same-size TRAP step.
    for sample in result.samples.iter().skip(1).chain(result.midpoint_history.iter().flatten()) {
        assert!((sample.values[0]-0.1).abs()<1e-10);
        assert!((sample.values[1]-10.*sample.time_s).abs()<1e-12);
    }
    assert_eq!(result.report.backward_euler_restarts.len(),2);
    assert!(result.report.prepared_reuses>0);
    assert!(result.report.prepared_factors>1);
    assert_eq!(result.report.linear_solves,1+3*result.report.attempts);
}

#[test]
fn a_current_slope_corner_reestablishes_flux_derivative_history() {
    let plan=compile(&parse("title: Current corner\nI1 0 a 0\nL1 a 0 10m\n.end\n").unwrap()).unwrap();
    let config=options(vec![Point{time_s:0.,value:0.},Point{time_s:0.0005,value:0.005},Point{time_s:0.001,value:0.015}],true);
    let result=configured::run(&plan,&DenseLu,&config,&false.into()).unwrap();
    for sample in result.samples.iter().skip(1).chain(result.midpoint_history.iter().flatten()) {
        let expected=if sample.time_s<=0.0005 {0.1}else{0.2};
        assert!((sample.values[0]-expected).abs()<1e-10,"{}: {}",sample.time_s,sample.values[0]);
    }
    assert_eq!(result.report.backward_euler_restarts.len(),4);
}

#[test]
fn curved_current_startup_reserves_voltage_derivative_accuracy_for_later_trapezoidal_steps() {
    let plan=compile(&parse("title: Curved current\nI1 0 a 0\nL1 a 0 10m\n.end\n").unwrap()).unwrap();
    let mut config=options(vec![Point{time_s:0.,value:0.},Point{time_s:0.001,value:0.01}],true);
    config.sources[0].waveform=serde_json::from_value(serde_json::json!({"kind":"time_expression","expression":
        {"op":"multiply","left":{"op":"multiply","left":{"op":"constant","value":10.0},"right":{"op":"input"}},
        "right":{"op":"exp","argument":{"op":"multiply","left":{"op":"constant","value":-5.0},"right":{"op":"input"}}}}})).unwrap();
    let result=configured::run(&plan,&DenseLu,&config,&false.into()).unwrap();
    for sample in result.samples.iter().skip(1) {
        let t=sample.time_s;
        let expected_voltage=0.1*(-5.*t).exp()*(1.-5.*t);
        assert!((sample.values[0]-expected_voltage).abs()<2e-7);
        assert!((sample.values[1]-10.*t*(-5.*t).exp()).abs()<1e-12);
    }
}

#[test]
fn memoryless_linear_circuits_do_not_gain_fictitious_storage_restarts() {
    let plan=compile(&parse("Memoryless\nI1 0 a 0\nR1 a 0 2\n.end\n").unwrap()).unwrap();
    let config=options(vec![Point{time_s:0.,value:0.},Point{time_s:0.001,value:0.01}],false);
    let result=configured::run(&plan,&DenseLu,&config,&false.into()).unwrap();
    assert!(result.report.backward_euler_restarts.is_empty());
    for sample in result.samples {assert!((sample.values[0]-20.*sample.time_s).abs()<1e-12);}
}

#[test]
fn public_capacitor_drive_current_and_physical_audits_use_the_actual_startup_method() {
    for adaptive in [false,true] {
        let mut config=options(vec![Point{time_s:0.,value:0.},Point{time_s:0.001,value:1.}],adaptive);
        config.sources[0].id="V1".into();
        let request=Request{schema_version:"1".into(),case_id:"clamped-capacitor".into(),
            circuit:parse("title: Voltage ramp\nV1 a 0 0\nC1 a 0 1u\n.end\n").unwrap(),
            analysis:Analysis::TransientConfigured{options:config},backend:"lu".into(),experiment:None};
        let result=api::run(&request).unwrap();
        let current=result.signals.iter().position(|s|s.id.eq_ignore_ascii_case("i(V1)")).unwrap();
        for sample in result.samples.iter().skip(1) {
            // The supply delivers C*dV/dt=1mA, hence negative P-to-N current.
            assert!((sample.values[current]+0.001).abs()<1e-10);
        }
        assert!(!result.integration.unwrap().backward_euler_restarts.is_empty());
        assert!(result.consistency.checks.iter().all(|c|c.status!=CheckStatus::Failed));
    }
}

#[test]
fn default_linear_trapezoidal_remains_the_pure_method_for_existing_api_callers() {
    let plan=compile(&parse("title: Pure TRAP\nR1 a 0 1\nC1 a 0 1\n.end\n").unwrap()).unwrap();
    let config=TransientConfig{stop_s:0.1,max_step_s:0.1,method:Method::Trapezoidal,
        initial_state:Some(vec![1.]),..Default::default()};
    let result=configured::run(&plan,&DenseLu,&config,&false.into()).unwrap();
    assert!((result.samples[1].values[0]-(1.-0.05)/(1.+0.05)).abs()<1e-14);
    assert!(result.report.backward_euler_restarts.is_empty());
}

#[test]
fn requested_public_midpoints_are_accepted_states_with_derived_currents_and_audits() {
    let mut config=options(vec![Point{time_s:0.,value:0.},Point{time_s:0.001,value:1.}],true);
    config.sources[0].id="V1".into();
    let request=Request{schema_version:"1".into(),case_id:"retained-midpoints".into(),
        circuit:parse("title: Voltage ramp\nV1 a 0 0\nC1 a 0 1u\n.end\n").unwrap(),
        analysis:Analysis::TransientConfigured{options:config},backend:"lu".into(),experiment:None};
    let old=api::run(&request).unwrap();
    let mut wire=serde_json::to_value(&request).unwrap();
    wire["analysis"]["options"]["retain_adaptive_midpoints"]=true.into();
    let expanded:Request=serde_json::from_value(wire).unwrap();
    let result=api::run(&expanded).unwrap();
    let report=result.integration.as_ref().unwrap();
    assert_eq!(result.samples.len(),old.samples.len()+report.retained_midpoints);
    assert!(result.samples.windows(2).all(|p|p[0].time_s<p[1].time_s));
    let current=result.signals.iter().position(|s|s.id.eq_ignore_ascii_case("i(V1)")).unwrap();
    for sample in result.samples.iter().skip(1) {assert!((sample.values[current]+0.001).abs()<1e-10);}
    assert!(result.consistency.checks.iter().all(|c|c.status!=CheckStatus::Failed));
}

#[test]
fn coupled_coils_with_a_smooth_sine_start_do_not_exhaust_the_minimum_step() {
    let _=tracing_subscriber::fmt().with_env_filter(tracing_subscriber::EnvFilter::from_default_env()).with_test_writer().try_init();
    let circuit=parse("title: Coupled sine\nV1 a 0 0\nR1 a b 1k\nR2 c 0 1k\nL1 b 0 1m\nL2 c 0 1m\n.end\n").unwrap();
    let mut wire=serde_json::to_value(circuit).unwrap();
    wire["elements"].as_array_mut().unwrap().push(serde_json::json!({"kind":"mutual_inductance","id":"K1","p":0,"n":0,"first":"L1","second":"L2","coefficient":0.75}));
    let circuit=serde_json::from_value(wire).unwrap();let plan=compile(&circuit).unwrap();
    let config=TransientConfig{stop_s:0.025,max_step_s:1e-4,max_steps:100000,
        method:Method::Trapezoidal,linear_trapezoidal_restarts:true,
        adaptive:Some(AdaptiveOptions{relative:1e-9,current_relative:None,voltage_absolute:1e-9,
            current_absolute:1e-12,min_step_s:1e-14,max_attempts:400000}),
        sources:vec![SourceOverride{id:"V1".into(),waveform:Waveform::Sine{
            offset:0.,amplitude:169.7,frequency_hz:60.,phase_rad:0.
        }}],..Default::default()};
    let result=configured::run(&plan,&circuit_simulator::backend_faer::FaerSparseLu,&config,&false.into()).unwrap();
    assert_eq!(result.samples.last().unwrap().time_s,0.025);
}
