use circuit_simulator::{backend::DenseLu,backend_faer::FaerSparseLu,compile::compile,configured::{self,Method,TransientConfig},linalg::LinearSolver,netlist::parse,sources::SourceOverride,waveform::Waveform};

fn one_step()->TransientConfig {
    let h=0.0007050472981602329;
    TransientConfig{stop_s:h,max_step_s:h,max_steps:4,method:Method::BackwardEuler,
        sources:vec![SourceOverride{id:"V1".into(),waveform:Waveform::Sine{offset:0.,amplitude:1.,frequency_hz:1.,phase_rad:2.*std::f64::consts::PI-2.*std::f64::consts::PI*h}}],..Default::default()}
}
fn check_one_step(solver:&dyn LinearSolver) {
    let plan=compile(&parse("title: tiny imposed source\nV1 in 0 0\nR1 in out 1\nC1 out 0 1\n.end\n").unwrap()).unwrap();
    let options=one_step();let wave=&options.sources[0].waveform;
    let old=wave.at(0.).unwrap();let exact=wave.at(options.stop_s).unwrap();assert_ne!(exact,0.);
    let result=configured::run(&plan,solver,&options,&false.into()).unwrap();
    let last=&result.samples.last().unwrap().values;
    // The source RHS is explicitly representable. Snapping it to zero or
    // accepting old+dx cancellation would violate the unchanged source row.
    assert!((last[0]-exact).abs()<=1e-10*exact.abs());
    let expected=(exact+old/options.stop_s)/(1.+1./options.stop_s);
    assert!((last[1]-expected).abs()<1e-15);
    assert!((last[2]-(last[1]-last[0])).abs()<1e-15);
    assert_eq!(result.report.linear_rc_absolute_recoveries,1);
    assert_eq!(result.report.line_absolute_recoveries,0);
    assert_eq!(result.report.linear_solves,3);
    assert_eq!(result.samples.len(),2);assert_eq!(result.report.accepted_steps,1);
}
#[test]
fn tiny_nonzero_source_after_verified_increment_remains_solvable_on_both_cpu_providers(){
    check_one_step(&DenseLu);check_one_step(&FaerSparseLu);
}

struct Counted {calls:std::sync::atomic::AtomicUsize,bad_call:Option<usize>}
impl LinearSolver for Counted {
    fn name(&self)->&'static str {"counted_rc_test"}
    fn solve(&self,a:&circuit_simulator::linalg::Matrix,b:&[f64])->circuit_simulator::error::SimResult<Vec<f64>> {
        let call=self.calls.fetch_add(1,std::sync::atomic::Ordering::Relaxed)+1;
        if self.bad_call==Some(call){return Ok(vec![0.;a.n]);}
        DenseLu.solve(a,b)
    }
}
#[test]
fn actual_provider_calls_and_corrupt_increment_or_retry_are_accounted_without_fallthrough() {
    let plan=compile(&parse("title: recovery count\nV1 in 0 0\nR1 in out 1\nC1 out 0 1\n.end\n").unwrap()).unwrap();
    for bad_call in [None,Some(2),Some(3)] {
        let solver=Counted{calls:0.into(),bad_call};
        let result=configured::run(&plan,&solver,&one_step(),&false.into());
        let calls=solver.calls.load(std::sync::atomic::Ordering::Relaxed);
        if bad_call.is_none(){let result=result.unwrap();assert_eq!(calls,3);assert_eq!(result.report.linear_solves,calls);assert_eq!(result.report.linear_rc_absolute_recoveries,1);}
        else {assert!(result.is_err());assert_eq!(calls,bad_call.unwrap());}
    }
}

#[cfg(feature="intel-opencl")]
#[test]
#[ignore="requires explicit trusted Intel provider; qualified --include-ignored run"]
fn actual_intel_preserves_tiny_nonzero_source_and_valid_rc_storage() {
    struct Session;impl Drop for Session{fn drop(&mut self){spice_intel_host::shutdown().unwrap();}}
    let _session=Session;let solver=circuit_simulator::registry::BackendRegistry::reference().get("intel").unwrap();
    assert!(solver.capabilities().gpu);check_one_step(solver.as_ref());
}

#[test]
fn public_api_preserves_physical_audits_and_nonzero_source_on_recovery() {
    let plan=compile(&parse("title: public recovery\nV1 in 0 0\nR1 in out 1\nC1 out 0 1\n.end\n").unwrap()).unwrap();
    for backend in ["lu","faer"] {
        let request:circuit_simulator::api::Request=serde_json::from_value(serde_json::json!({"schema_version":"1","case_id":"rc-recovery-public","backend":backend,"circuit":plan.circuit(),"analysis":{"kind":"transient_configured","options":one_step()}})).unwrap();
        let result=circuit_simulator::api::run(&request).unwrap();
        assert!(result.complete);assert!(!result.consistency.has_failures());
        let integration=result.integration.unwrap();assert_eq!(integration.linear_rc_absolute_recoveries,1);assert_eq!(integration.linear_solves,3);
        let expected=one_step().sources[0].waveform.at(one_step().stop_s).unwrap();
        assert_eq!(result.samples.last().unwrap().values[0],expected);
    }
}

#[test]
fn ordinary_zero_offset_frontend_damped_sine_profile_matches_independent_rc_convolution() {
    use circuit_simulator::adaptive::AdaptiveOptions;
    let plan=compile(&parse("title: ordinary zero-offset sinusoidal RC\nV1 in 0 0\nR1 in out 1\nC1 out 0 1\n.end\n").unwrap()).unwrap();
    let config=TransientConfig{stop_s:1.,max_step_s:0.001,max_steps:10_000,method:Method::Trapezoidal,
        sources:vec![SourceOverride{id:"V1".into(),waveform:Waveform::DampedSine{offset:0.,amplitude:1.,frequency_hz:1.,delay_s:0.,damping_per_s:0.,phase_rad:0.}}],
        adaptive:Some(AdaptiveOptions{relative:1e-7,current_relative:None,voltage_absolute:1e-9,current_absolute:1e-9,min_step_s:1e-12,max_attempts:40_000}),linear_trapezoidal_restarts:true,retain_adaptive_midpoints:true,..Default::default()};
    for solver in [&DenseLu as &dyn LinearSolver,&FaerSparseLu] {
        let result=configured::run(&plan,solver,&config,&false.into()).unwrap();
        assert!(result.report.linear_rc_absolute_recoveries>0);
        // Recovery eligibility is separate from the not-yet-qualified general
        // damped-sine interpolation policy. This check uses solved endpoints.
        assert!(!result.report.linear_rc_interpolation_control);
        let w=2.*std::f64::consts::PI;
        for sample in &result.samples {
            let t=sample.time_s;let source=(w*t).sin();
            let cap=((w*t).sin()-w*(w*t).cos()+w*(-t).exp())/(1.+w*w);
            assert!((sample.values[0]-source).abs()<=source.abs()*1e-10+1e-30);
            assert!((sample.values[1]-cap).abs()<3e-7);
            assert!((sample.values[2]-(cap-source)).abs()<3e-7);
        }
    }
}

proptest::proptest! {
    #![proptest_config(proptest::test_runner::Config{cases:32,rng_seed:proptest::test_runner::RngSeed::Fixed(20261202982),failure_persistence:None,..Default::default()})]
    #[test]
    fn signed_crossings_and_power_of_two_source_units_keep_all_solver_calls(exp in -12i32..13,crossing in 1u32..5) {
        let plan=compile(&parse("title: scaled tiny source\nV1 in 0 0\nR1 in out 1\nC1 out 0 1\n.end\n").unwrap()).unwrap();
        let mut config=one_step();let amplitude=2f64.powi(exp);
        config.sources[0].waveform=Waveform::Sine{offset:0.,amplitude,frequency_hz:1.,phase_rad:f64::from(crossing)*std::f64::consts::PI-2.*std::f64::consts::PI*config.stop_s};
        let exact=config.sources[0].waveform.at(config.stop_s).unwrap();
        let solver=Counted{calls:0.into(),bad_call:None};let result=configured::run(&plan,&solver,&config,&false.into()).unwrap();
        let measured=solver.calls.load(std::sync::atomic::Ordering::Relaxed);
        proptest::prop_assert_eq!(result.report.linear_solves,measured);
        proptest::prop_assert!(result.report.linear_rc_absolute_recoveries<=1);
        proptest::prop_assert!((result.samples.last().unwrap().values[0]-exact).abs()<=1e-10*exact.abs());
    }
}

#[test]
fn recovery_attempts_on_rejected_trials_remain_in_actual_solve_totals() {
    use circuit_simulator::adaptive::AdaptiveOptions;
    let plan=compile(&parse("title: rejected recovery trials\nV1 in 0 0\nR1 in out 1\nC1 out 0 1\n.end\n").unwrap()).unwrap();
    let mut config=one_step();config.max_steps=1000;
    config.adaptive=Some(AdaptiveOptions{relative:1e-5,current_relative:None,voltage_absolute:1e-10,current_absolute:1e-10,min_step_s:1e-12,max_attempts:1000});
    let solver=Counted{calls:0.into(),bad_call:None};
    let result=configured::run(&plan,&solver,&config,&false.into()).unwrap();
    assert!(result.report.rejected_steps>0);assert!(result.report.linear_rc_absolute_recoveries>=4);
    assert_eq!(result.report.linear_solves,solver.calls.load(std::sync::atomic::Ordering::Relaxed));
    assert!(result.samples.windows(2).all(|p|p[0].time_s<p[1].time_s));
    for sample in &result.samples {
        let expected=config.sources[0].waveform.at(sample.time_s).unwrap();
        assert!((sample.values[0]-expected).abs()<=expected.abs()*1e-10+1e-30);
    }
}
