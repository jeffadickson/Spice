//! Independent contract for LTE-disabled linear iteration control and authored stops.
use circuit_simulator::{
    api::{Request, run},
    configured::TransientConfig,
};
fn request() -> Request {
    serde_json::from_value(serde_json::json!({"schema_version":"1","case_id":"linear-error-control","backend":"faer","circuit":{"nodes":["0","in","out"],"elements":[{"kind":"voltage","id":"V1","p":1,"n":0,"volts":2.0},{"kind":"resistor","id":"R1","p":1,"n":2,"ohms":1.0},{"kind":"capacitor","id":"C1","p":2,"n":0,"farads":1.0}]},"analysis":{"kind":"transient_configured","options":{"stop_s":0.005,"max_step_s":0.001,"max_steps":1000,"method":"trapezoidal","iteration_control":"xyce710_linear","linear_trapezoidal_restarts":true,"breakpoints_s":[0.001,0.002,0.003,0.004],"sources":[{"id":"V1","waveform":{"kind":"exponential","initial":2.0,"pulsed":7.0,"rise_delay_s":0.001,"rise_tau_s":0.001,"fall_delay_s":1.0,"fall_tau_s":0.001}}]}}})).unwrap()
}
#[test]
fn explicit_linear_iteration_control_has_no_lte_but_keeps_events_and_physics() {
    let result = run(&request()).unwrap();
    assert!(result.complete);
    let report = result.integration.as_ref().unwrap();
    assert_eq!(report.time_control, "linear_iteration");
    assert_eq!(report.rejected_steps, 0);
    assert_eq!(report.retained_midpoints, 0);
    assert!(!result.consistency.has_failures());
    for event in [0.001, 0.002, 0.003, 0.004] {
        assert!(result.samples.iter().any(|s| s.time_s == event));
    }
    assert!(
        (result.samples[1].time_s - 0.000005).abs() < 1e-18,
        "initial0.005 event-span proposal"
    );
    assert!(
        (result.samples[2].time_s - 0.000015).abs() < 1e-18,
        "zero Newton iterations must double the accepted-step proposal"
    );
    assert!(
        (result.samples[3].time_s - 0.000035).abs() < 1e-18,
        "growth is repeated before the interval ceiling"
    );
    for pair in result.samples.windows(2) {
        assert!(pair[1].time_s > pair[0].time_s);
        assert!(pair[1].time_s - pair[0].time_s <= 0.0001 + 1e-18);
    }
    for sample in &result.samples {
        let t = (sample.time_s - 0.001).max(0.);
        let source = 2. + 5. * (1. - (-t / 0.001).exp());
        assert!((sample.values[0] - source).abs() < 1e-12);
        let capacitor = 2.
            + 5. * ((1. - (-t).exp()) - 0.001 / (0.001 - 1.) * ((-t / 0.001).exp() - (-t).exp()));
        assert!(
            (sample.values[1] - capacitor).abs() < 2e-5,
            "independent RC convolution"
        );
    }
}
#[test]
fn iteration_mode_cannot_hide_conflicting_adaptive_policy() {
    let value = serde_json::json!({"stop_s":1.,"max_step_s":0.1,"max_steps":100,"iteration_control":"xyce710_linear","adaptive":{"relative":1e-4,"voltage_absolute":1e-6,"current_absolute":1e-9,"min_step_s":1e-9,"max_attempts":100}});
    let options: TransientConfig = serde_json::from_value(value).unwrap();
    assert!(options.validate().is_err());
}
#[test]
fn nonlinear_or_nonflat_source_profiles_are_not_admitted_by_recognizing_the_name() {
    let mut value = serde_json::to_value(request()).unwrap();
    value["circuit"]["elements"].as_array_mut().unwrap().push(serde_json::json!({"kind":"diode","id":"D1","p":2,"n":0,"saturation_amps":1e-12,"thermal_volts":0.025}));
    let nonlinear: Request = serde_json::from_value(value).unwrap();
    assert_eq!(
        run(&nonlinear).unwrap_err().code,
        circuit_simulator::error::ErrorCode::Unsupported
    );
    let mut value = serde_json::to_value(request()).unwrap();
    value["analysis"]["options"]["sources"][0]["waveform"]["rise_delay_s"] = serde_json::json!(0.);
    let nonflat: Request = serde_json::from_value(value).unwrap();
    assert_eq!(
        run(&nonflat).unwrap_err().code,
        circuit_simulator::error::ErrorCode::Unsupported
    );
}
#[test]
fn work_exhaustion_and_unrepresentable_initial_step_remain_atomic_failures() {
    let mut value = serde_json::to_value(request()).unwrap();
    value["analysis"]["options"]["max_steps"] = serde_json::json!(1);
    let bounded: Request = serde_json::from_value(value).unwrap();
    assert_eq!(
        run(&bounded).unwrap_err().code,
        circuit_simulator::error::ErrorCode::ResourceExhausted
    );
    let mut value = serde_json::to_value(request()).unwrap();
    value["analysis"]["options"]["stop_s"] = serde_json::json!(f64::from_bits(1));
    value["analysis"]["options"]["max_step_s"] = serde_json::json!(f64::from_bits(1));
    value["analysis"]["options"]["breakpoints_s"] = serde_json::json!([]);
    let tiny: Request = serde_json::from_value(value).unwrap();
    let failure = run(&tiny).unwrap_err();
    assert_eq!(
        failure.code,
        circuit_simulator::error::ErrorCode::NumericalFailure
    );
    assert!(
        failure.message.contains("iteration step"),
        "precision guard must execute without a secondary validator masking it: {}",
        failure.message
    );
}
proptest::proptest! {
 #![proptest_config(proptest::test_runner::Config{cases:32,rng_seed:proptest::test_runner::RngSeed::Fixed(202612030986),..proptest::test_runner::Config::default()})]
 #[test]
 fn scaled_event_intervals_retain_order_and_ceiling(factor in 10u32..1000){
  let scale=factor as f64*1e-6;let mut value=serde_json::to_value(request()).unwrap();let options=&mut value["analysis"]["options"];options["stop_s"]=serde_json::json!(5.*scale);options["max_step_s"]=serde_json::json!(scale);options["breakpoints_s"]=serde_json::json!([scale,2.*scale,3.*scale,4.*scale]);options["sources"][0]["waveform"]["rise_delay_s"]=serde_json::json!(scale);options["sources"][0]["waveform"]["rise_tau_s"]=serde_json::json!(scale);let input:Request=serde_json::from_value(value).unwrap();let result=run(&input).unwrap();for event in [scale,2.*scale,3.*scale,4.*scale]{proptest::prop_assert!(result.samples.iter().any(|s|s.time_s==event));}for pair in result.samples.windows(2){proptest::prop_assert!(pair[1].time_s>pair[0].time_s);proptest::prop_assert!(pair[1].time_s-pair[0].time_s<=scale/10.+64.*f64::EPSILON*scale);}
 }
}
#[test]
fn separated_stop_scale_cannot_pull_an_event_beyond_the_iteration_proposal() {
    use circuit_simulator::{
        api::Analysis,
        backend::DenseLu,
        compile::compile,
        configured::run_observed,
        error::{ErrorCode, SimError},
    };
    let mut input = request();
    let Analysis::TransientConfigured { options } = &mut input.analysis else {
        unreachable!()
    };
    options.stop_s = 1.;
    options.max_step_s = 1.;
    options.breakpoints_s = vec![1e-15];
    if let circuit_simulator::waveform::Waveform::Exponential { rise_delay_s, .. } =
        &mut options.sources[0].waveform
    {
        *rise_delay_s = 1e-15;
    }
    let plan = compile(&input.circuit).unwrap();
    let Analysis::TransientConfigured { options } = &input.analysis else {
        unreachable!()
    };
    let mut first = 0.;
    let result = run_observed(&plan, &DenseLu, options, &false.into(), |sample| {
        if sample.time_s > 0. {
            first = sample.time_s;
            return Err(SimError::new(
                ErrorCode::Cancelled,
                "first-step witness complete",
            ));
        }
        Ok(())
    });
    assert_eq!(
        result.err().expect("observer must stop the witness").code,
        ErrorCode::Cancelled
    );
    assert!(
        (first - 5e-18).abs() < 1e-31,
        "stop-scaled rounding widened first interval to{first:.17e}"
    );
    assert!(first <= 1e-16);
}
#[test]
fn primary_restart_keeps_a_smaller_actual_clipped_remainder() {
    let mut input = request();
    let circuit_simulator::api::Analysis::TransientConfigured { options } = &mut input.analysis
    else {
        unreachable!()
    };
    options.max_step_s = 71e-6;
    let result = run(&input).unwrap();
    let index = result
        .samples
        .iter()
        .position(|s| s.time_s == 0.001)
        .unwrap();
    let before = 0.001 - result.samples[index - 1].time_s;
    let after = result.samples[index + 1].time_s - 0.001;
    assert!((before - 2e-6).abs() < 1e-16);
    assert!(
        after <= before + 1e-18,
        "restart must not enlarge the clipped prior interval"
    );
    assert!(
        after < 7e-6,
        "witness must distinguish the primary MIN rule from0.1*saved alone"
    );
}
