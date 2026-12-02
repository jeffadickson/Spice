use circuit_simulator::{adaptive::AdaptiveOptions,backend::DenseLu,compile::compile,configured::{self,Method,TransientConfig},netlist::parse,sources::SourceOverride,waveform::Waveform};

fn options() -> TransientConfig {
    TransientConfig {stop_s:0.005,max_step_s:0.0001,max_steps:100_000,
        method:Method::Trapezoidal,linear_trapezoidal_restarts:true,
        sources:vec![SourceOverride{id:"V1".into(),waveform:Waveform::Exponential{initial:2.,pulsed:7.,rise_delay_s:0.001,rise_tau_s:0.001,fall_delay_s:1.,fall_tau_s:0.001}}],
        adaptive:Some(AdaptiveOptions{relative:1e-4,current_relative:Some(1e-4),voltage_absolute:1e-6,current_absolute:1e-9,min_step_s:1e-13,max_attempts:400_000}),..Default::default()}
}
fn source(t:f64)->f64 {2.+5.*(1.-(-(t-0.001).max(0.)/0.001).exp())}
fn capacitor(t:f64)->f64 {let t=(t-0.001).max(0.);2.+5.*(1.-((-t).exp()-0.001*(-t/0.001).exp())/0.999)}

#[test]
fn series_rc_off_grid_source_storage_and_current_follow_independent_convolution() {
    check_curve(&DenseLu,options());
    check_curve(&circuit_simulator::backend_faer::FaerSparseLu,options());
    let mut be=options();be.method=Method::BackwardEuler;check_curve(&DenseLu,be);
}
fn check_curve(solver:&dyn circuit_simulator::linalg::LinearSolver, config:TransientConfig) {
    let plan=compile(&parse("title: RC output resolution\nV1 in 0 2\nR1 in out 1\nC1 out 0 1\n.end\n").unwrap()).unwrap();
    let result=configured::run(&plan,solver,&config,&false.into()).unwrap();
    eprintln!("provider={} samples={} accepted={} rejected={}",solver.name(),result.samples.len(),result.report.accepted_steps,result.report.rejected_steps);
    assert!(result.report.linear_rc_interpolation_control);
    assert!(!result.report.memoryless_interpolation_control);
    // The ideal source already agrees at endpoints; that alone cannot certify
    // straight-line output interpolation between accepted coordinates.
    for row in &result.samples {assert!((row.values[0]-source(row.time_s)).abs()<1e-12);}
    for pair in result.samples.windows(2) {
        for fraction in [0.17,0.37,0.73] {
            let t=pair[0].time_s+fraction*(pair[1].time_s-pair[0].time_s);
            let actual:Vec<f64>=pair[0].values.iter().zip(&pair[1].values).map(|(a,b)|a+fraction*(b-a)).collect();
            for (index,expected,absolute) in [(0,source(t),1e-6),(1,capacitor(t),1e-6),(2,capacitor(t)-source(t),1e-9)] {
                let bound=absolute+1e-4*expected.abs();
                assert!((actual[index]-expected).abs()<=bound,"t={t:e} index={index} value={} truth={expected} bound={bound}",actual[index]);
            }
        }
    }
}

#[test]
fn constrained_capacitor_explicit_state_and_storage_island_keep_existing_policy() {
    for text in ["title: ideal constrained\nV1 in 0 2\nC1 in 0 1\n.end\n", "title: current storage\nV1 in 0 2\nR1 in 0 1\nI1 out 0 0\nC1 out 0 1\n.end\n"] {
        let plan=compile(&parse(text).unwrap()).unwrap();
        let mut config=options();config.stop_s=0.0001;
        let result=configured::run(&plan,&DenseLu,&config,&false.into());
        // A current-only storage island can refuse its singular DC bias; the
        // directly constrained capacitor must run under its existing policy.
        if text.contains("ideal constrained") {assert!(!result.unwrap().report.linear_rc_interpolation_control);}
        else {assert!(result.is_err());}
    }
    let plan=compile(&parse("title: explicit initial state\nV1 in 0 2\nR1 in out 1\nC1 out 0 1\n.end\n").unwrap()).unwrap();
    let mut config=options();config.stop_s=0.0001;config.initial_state=Some(vec![2.,2.,0.]);
    assert!(!configured::run(&plan,&DenseLu,&config,&false.into()).unwrap().report.linear_rc_interpolation_control);
}

#[test]
fn minimum_step_refuses_unresolved_rc_curvature_without_consuming_attempt_budget() {
    let plan=compile(&parse("title: unresolved curve\nV1 in 0 2\nR1 in out 1\nC1 out 0 1\n.end\n").unwrap()).unwrap();
    let mut config=options();config.adaptive.as_mut().unwrap().min_step_s=0.0001;
    let error=configured::run(&plan,&DenseLu,&config,&false.into()).err().expect("unresolved curvature must refuse");
    assert_eq!(error.code,circuit_simulator::error::ErrorCode::NumericalFailure);
    assert!(error.message.contains("minimum step"));
}

#[test]
fn discontinuous_source_profiles_do_not_opt_into_continuous_rc_resolution() {
    let plan=compile(&parse("title: source jump exclusion\nV1 in 0 2\nR1 in out 1\nC1 out 0 1\n.end\n").unwrap()).unwrap();
    let mut config=options();config.stop_s=0.0001;
    config.sources[0].waveform=Waveform::Pulse{low:2.,high:7.,delay_s:1.,rise_s:0.,fall_s:0.,width_s:1.,period_s:3.};
    let result=configured::run(&plan,&DenseLu,&config,&false.into()).unwrap();
    assert!(!result.report.linear_rc_interpolation_control);
}

proptest::proptest! {
    #![proptest_config(proptest::test_runner::Config{cases:24,rng_seed:proptest::test_runner::RngSeed::Fixed(20261202981),failure_persistence:None,..Default::default()})]
    #[test]
    fn seeded_step_ceilings_do_not_hide_off_grid_curvature(ceiling in 25u32..201) {
        let mut config=options();config.max_step_s=f64::from(ceiling)*1e-6;
        check_curve(&DenseLu,config);
    }
}

#[cfg(feature="intel-opencl")]
#[test]
#[ignore="requires explicit trusted Windows Intel provider; run qualified with --include-ignored"]
fn actual_intel_rc_output_resolution_matches_independent_storage_and_current() {
    struct Session;impl Drop for Session {fn drop(&mut self){spice_intel_host::shutdown().unwrap();}}
    let _session=Session;
    let provider=circuit_simulator::registry::BackendRegistry::reference().get("intel").unwrap();
    assert!(provider.capabilities().gpu);
    check_curve(provider.as_ref(),options());
}

#[test]
fn source_corners_authored_endpoints_and_maximum_step_survive_rc_retries() {
    use circuit_simulator::waveform::Point;
    let plan=compile(&parse("title: RC corners\nV1 in 0 2\nR1 in out 1\nC1 out 0 1\n.end\n").unwrap()).unwrap();
    let mut config=options();config.breakpoints_s=vec![0.00017,0.0017,0.0049];
    config.sources[0].waveform=Waveform::Pwl{points:vec![Point{time_s:0.,value:2.},Point{time_s:0.0013,value:2.},Point{time_s:0.0027,value:7.},Point{time_s:0.005,value:7.}]};
    let result=configured::run(&plan,&DenseLu,&config,&false.into()).unwrap();
    assert!(result.report.linear_rc_interpolation_control);
    for event in [0.00017,0.0013,0.0017,0.0027,0.0049] {assert_eq!(result.samples.iter().filter(|s|s.time_s==event).count(),1);}
    assert!(result.samples.windows(2).all(|p|p[1].time_s>p[0].time_s&&p[1].time_s-p[0].time_s<=config.max_step_s*(1.+1e-12)));
    assert!(result.report.attempts<=config.adaptive.unwrap().max_attempts);
}
