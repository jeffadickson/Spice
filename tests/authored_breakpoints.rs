use circuit_simulator::{backend::DenseLu,compile::compile,configured::{self,TransientConfig},netlist::parse};
use circuit_simulator::{adaptive::AdaptiveOptions,sources::SourceOverride,waveform::{Point,Waveform}};

#[test]
fn authored_events_are_accepted_exactly_without_replacing_the_source_or_step_ceiling() {
    let plan=compile(&parse("title: authored knots\nV1 in 0 1\nR1 in out 1000\nC1 out 0 0.000001\n.end\n").unwrap()).unwrap();
    let config:TransientConfig=serde_json::from_value(serde_json::json!({
        "stop_s":0.005,"max_step_s":0.0003,"max_steps":1000,
        "breakpoints_s":[0.00017,0.00053,0.0017,0.00491]
    })).unwrap();
    let result=configured::run(&plan,&DenseLu,&config,&false.into()).unwrap();
    for event in [0.00017,0.00053,0.0017,0.00491] {
        assert_eq!(result.samples.iter().filter(|s|s.time_s==event).count(),1);
    }
    assert!(result.samples.windows(2).all(|s|s[1].time_s>s[0].time_s&&s[1].time_s-s[0].time_s<0.000300000001));
}

#[test]
fn authored_and_source_events_survive_adaptive_control_and_preserve_actual_drive_values() {
    let plan=compile(&parse("title: both event populations\nV1 in 0 0\nR1 in out 1000\nC1 out 0 0.000001\n.end\n").unwrap()).unwrap();
    let config=TransientConfig{stop_s:0.003,max_step_s:0.0004,max_steps:10000,
        method:configured::Method::Trapezoidal,linear_trapezoidal_restarts:true,
        breakpoints_s:vec![0.00017,0.00053,0.0017],
        sources:vec![SourceOverride{id:"V1".into(),waveform:Waveform::Pwl{points:vec![
            Point{time_s:0.,value:0.},Point{time_s:0.00031,value:1.},
            Point{time_s:0.00077,value:0.5},Point{time_s:0.003,value:1.} ]}}],
        adaptive:Some(AdaptiveOptions{relative:1e-6,current_relative:Some(1e-4),voltage_absolute:1e-9,current_absolute:1e-9,min_step_s:1e-13,max_attempts:40000}),
        ..Default::default()};
    let result=configured::run(&plan,&DenseLu,&config,&false.into()).unwrap();
    for event in [0.00017,0.00031,0.00053,0.00077,0.0017] {
        let rows:Vec<_>=result.samples.iter().filter(|s|s.time_s==event).collect();assert_eq!(rows.len(),1);
        let expected=if event<=0.00031 {event/0.00031}
            else if event<=0.00077 {1.-0.5*(event-0.00031)/(0.00077-0.00031)}
            else {0.5+0.5*(event-0.00077)/(0.003-0.00077)};
        assert!((rows[0].values[0]-expected).abs()<1e-12);
        // Independent RC convolution for the three piecewise-linear slopes.
        let ramp=|t:f64|if t<=0.{0.}else{t-0.001*(-(-t/0.001).exp_m1())};
        let first=1./0.00031;let second=-0.5/(0.00077-0.00031);let third=0.5/(0.003-0.00077);
        let output=first*ramp(event)+(second-first)*ramp(event-0.00031)+(third-second)*ramp(event-0.00077);
        assert!((rows[0].values[1]-output).abs()<5e-6,"t={event}: {} != {output}",rows[0].values[1]);
    }
    assert!(result.report.attempts<=40000);
}

#[test]
fn invalid_events_and_explicit_replay_conflicts_fail_before_any_state_is_published() {
    let bounded:Vec<_>=(0..1024).map(|i|f64::from(i)*1e-6).collect();
    assert!(TransientConfig{breakpoints_s:bounded.clone(),..Default::default()}.validate().is_ok());
    let mut oversized=bounded;oversized.push(0.001024);
    assert!(TransientConfig{breakpoints_s:oversized,..Default::default()}.validate().is_err());
    for points in [vec![-1.],vec![f64::NAN],vec![f64::INFINITY],vec![0.006],vec![0.001,0.001],vec![0.002,0.001],vec![0.;1025]] {
        let config=TransientConfig{breakpoints_s:points,..Default::default()};
        assert!(config.validate().unwrap_err().to_string().contains("authored breakpoints"));
    }
    let config=TransientConfig{stop_s:0.002,max_step_s:0.001,
        accepted_times_s:Some(vec![0.,0.001,0.002]),breakpoints_s:vec![0.0005],..Default::default()};
    assert!(config.validate().unwrap_err().to_string().contains("omits an authored breakpoint"));
    assert!(TransientConfig{breakpoints_s:vec![0.,0.001,0.002],..config}.validate().is_ok());
    assert!(TransientConfig{stop_s:0.001,max_step_s:0.001,accepted_times_s:Some(vec![0.,0.001]),
        breakpoints_s:vec![-0.],..Default::default()}.validate().is_ok());
}

#[test]
fn biased_linear_storage_keeps_physical_kcl_at_a_tiny_first_interval() {
    use circuit_simulator::api::{self,Analysis,Request};
    let circuit=parse("title: biased storage precision\nVoff a 0 2\nVexp input a 0\nR1 input out 1\nC1 out 0 1\n.end\n").unwrap();
    for backend in ["lu","faer"] {
        let config=TransientConfig{stop_s:0.005,max_step_s:0.0001,max_steps:100000,
            method:configured::Method::Trapezoidal,linear_trapezoidal_restarts:true,retain_adaptive_midpoints:true,
            adaptive:Some(AdaptiveOptions{relative:1e-7,current_relative:Some(1e-4),voltage_absolute:1e-9,current_absolute:1e-9,min_step_s:1e-13,max_attempts:400000}),
            breakpoints_s:vec![0.001,0.002,0.003,0.004],..Default::default()};
        let result=api::run(&Request{schema_version:"1".into(),case_id:"biased-precision".into(),circuit:circuit.clone(),analysis:Analysis::TransientConfigured{options:config},backend:backend.into(),experiment:None}).unwrap();
        assert!(result.consistency.checks.iter().all(|c|c.status!=circuit_simulator::audit::CheckStatus::Failed));
        for sample in result.samples {assert!(sample.values[0].is_finite());}
    }
}
