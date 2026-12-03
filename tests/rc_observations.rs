//! Output queries must not become hidden integration steps or analytic storage replacements.
use circuit_simulator::api::{Request, run};
fn request(queries: Option<Vec<f64>>) -> Request {
    let mut value = serde_json::json!({"schema_version":"1","case_id":"rc-observation","backend":"faer","circuit":{"nodes":["0","in","out"],"elements":[{"kind":"voltage","id":"V1","p":1,"n":0,"volts":2.},{"kind":"resistor","id":"R1","p":1,"n":2,"ohms":1.},{"kind":"capacitor","id":"C1","p":2,"n":0,"farads":1.}]},"analysis":{"kind":"transient_configured","options":{"stop_s":0.005,"max_step_s":0.001,"max_steps":1000,"method":"trapezoidal","iteration_control":"xyce710_linear","linear_trapezoidal_restarts":true,"breakpoints_s":[0.001,0.002,0.003,0.004],"sources":[{"id":"V1","waveform":{"kind":"exponential","initial":2.,"pulsed":7.,"rise_delay_s":0.001,"rise_tau_s":0.001,"fall_delay_s":1.,"fall_tau_s":0.001}}]}}});
    if let Some(times) = queries {
        value["analysis"]["options"]["observation_times_s"] = serde_json::json!(times);
    }
    serde_json::from_value(value).unwrap()
}
fn source(t: f64) -> f64 {
    2. + 5. * (1. - (-((t - 0.001).max(0.)) / 0.001).exp())
}
fn cap(t: f64) -> f64 {
    let u = (t - 0.001).max(0.);
    2. + 5. * ((1. - (-u).exp()) - 0.001 / (0.001 - 1.) * ((-u / 0.001).exp() - (-u).exp()))
}
#[test]
fn off_grid_algebraic_values_use_known_source_and_interpolated_real_storage() {
    let times = vec![0.0005, 0.0010001, 0.0012345, 0.0023456, 0.004321, 0.005];
    let result = run(&request(Some(times.clone()))).unwrap();
    let data = serde_json::to_value(&result).unwrap();
    let observations = &data["observations"];
    let samples = observations["samples"]
        .as_array()
        .expect("separate typed observation result");
    assert_eq!(samples.len(), times.len());
    for (sample, t) in samples.iter().zip(times) {
        assert_eq!(sample["time_s"].as_f64().unwrap(), t);
        let values = sample["values"].as_array().unwrap();
        let v = values[0].as_f64().unwrap();
        let c = values[1].as_f64().unwrap();
        let i = values[2].as_f64().unwrap();
        assert!((v - source(t)).abs() < 1e-12);
        assert!((c - cap(t)).abs() < 5e-6);
        assert!((i + source(t) - cap(t)).abs() < 1e-9 + 1e-4 * (source(t) - cap(t)).abs());
        assert!((i + v - c).abs() < 1e-12, "independent R/source KCL");
    }
    assert_eq!(observations["info"]["profile"], "grounded_rc_algebraic_v1");
    assert_eq!(observations["info"]["backend_id"], data["backend"]["id"]);
    assert!(
        observations["consistency"]["checks"]
            .as_array()
            .unwrap()
            .iter()
            .any(|c| c["status"] == "not_checked" && c["id"] == "observation_storage_derivative")
    );
}
#[test]
fn arbitrary_queries_preserve_every_accepted_bit_and_controller_decision() {
    let baseline = run(&request(None)).unwrap();
    let observed = run(&request(Some(vec![
        0.,
        0.0000137,
        0.001000031,
        0.0018372,
        0.004999991,
        0.005,
    ])))
    .unwrap();
    assert_eq!(baseline.samples.len(), observed.samples.len());
    for (a, b) in baseline.samples.iter().zip(&observed.samples) {
        assert_eq!(a.time_s.to_bits(), b.time_s.to_bits());
        assert_eq!(
            a.values.iter().map(|v| v.to_bits()).collect::<Vec<_>>(),
            b.values.iter().map(|v| v.to_bits()).collect::<Vec<_>>()
        );
    }
    assert_eq!(
        serde_json::to_value(&baseline.integration).unwrap(),
        serde_json::to_value(&observed.integration).unwrap()
    );
    assert_eq!(
        serde_json::to_value(&baseline.consistency).unwrap(),
        serde_json::to_value(&observed.consistency).unwrap()
    );
    let data = serde_json::to_value(&observed).unwrap();
    assert_eq!(
        data["observations"]["info"]["physical_request_sha256"],
        baseline.request_sha256
    );
}
#[test]
fn accepted_queries_return_original_states_without_new_solves() {
    let baseline = run(&request(None)).unwrap();
    let queries = baseline.samples.iter().map(|s| s.time_s).collect();
    let observed = run(&request(Some(queries))).unwrap();
    let data = serde_json::to_value(&observed).unwrap();
    let samples = data["observations"]["samples"].as_array().unwrap();
    for (original, query) in baseline.samples.iter().zip(samples) {
        for (v, q) in original
            .values
            .iter()
            .zip(query["values"].as_array().unwrap())
        {
            assert_eq!(v.to_bits(), q.as_f64().unwrap().to_bits());
        }
    }
    assert_eq!(data["observations"]["info"]["linear_solves"], 0);
}
fn assert_same_accepted(
    a: &circuit_simulator::api::Manifest,
    b: &circuit_simulator::api::Manifest,
) {
    assert_eq!(a.samples.len(), b.samples.len());
    for (x, y) in a.samples.iter().zip(&b.samples) {
        assert_eq!(x.time_s.to_bits(), y.time_s.to_bits());
        assert_eq!(
            x.values.iter().map(|v| v.to_bits()).collect::<Vec<_>>(),
            y.values.iter().map(|v| v.to_bits()).collect::<Vec<_>>()
        );
    }
    assert_eq!(
        serde_json::to_value(&a.integration).unwrap(),
        serde_json::to_value(&b.integration).unwrap()
    );
    assert_eq!(
        serde_json::to_value(&a.consistency).unwrap(),
        serde_json::to_value(&b.consistency).unwrap()
    );
}
#[test]
fn shared_storage_reversed_orientation_and_internal_name_collision_preserve_columns() {
    let mut value = serde_json::to_value(request(Some(vec![0.0012345, 0.0034567]))).unwrap();
    let elements = value["circuit"]["elements"].as_array_mut().unwrap();
    elements[2]["p"] = serde_json::json!(0);
    elements[2]["n"] = serde_json::json!(2);
    elements[2]["farads"] = serde_json::json!(0.5);
    elements.push(serde_json::json!({"kind":"capacitor","id":"__OBSERVATION_STORAGE_0","p":2,"n":0,"farads":0.5}));
    let result = run(&serde_json::from_value(value).unwrap()).unwrap();
    let output = result.observations.unwrap();
    assert_eq!(output.info.storage_nodes, vec!["out"]);
    for sample in output.samples {
        assert_eq!(sample.values.len(), 3);
        assert!((sample.values[0] - source(sample.time_s)).abs() < 1e-12);
        assert!((sample.values[1] - cap(sample.time_s)).abs() < 5e-6);
        assert!((sample.values[2] + sample.values[0] - sample.values[1]).abs() < 1e-12);
    }
}
#[test]
fn unqualified_storage_topologies_fail_before_publishing_observations() {
    for fault in ["floating", "source_touched", "no_storage"] {
        let mut value = serde_json::to_value(request(Some(vec![0.0012]))).unwrap();
        let elements = value["circuit"]["elements"].as_array_mut().unwrap();
        match fault {
            "floating" => elements[2]["n"] = serde_json::json!(1),
            "source_touched" => elements[2]["p"] = serde_json::json!(1),
            _ => {
                elements.remove(2);
            }
        }
        let failure = run(&serde_json::from_value(value).unwrap()).unwrap_err();
        assert_eq!(
            failure.code,
            circuit_simulator::error::ErrorCode::Unsupported,
            "{fault}:{}",
            failure.message
        );
    }
}
#[test]
fn adaptive_private_midpoints_match_publication_and_reuse_exact_bits() {
    let mut value = serde_json::to_value(request(None)).unwrap();
    let options = &mut value["analysis"]["options"];
    options.as_object_mut().unwrap().remove("iteration_control");
    options["adaptive"] = serde_json::json!({"relative":1e-4,"voltage_absolute":1e-6,"current_absolute":1e-9,"min_step_s":1e-12,"max_attempts":10000});
    let private_request: Request = serde_json::from_value(value.clone()).unwrap();
    let private = run(&private_request).unwrap();
    value["analysis"]["options"]["retain_adaptive_midpoints"] = serde_json::json!(true);
    let public_request: Request = serde_json::from_value(value).unwrap();
    let public = run(&public_request).unwrap();
    assert!(public.samples.len() > private.samples.len());
    let mut queried = serde_json::to_value(&private_request).unwrap();
    queried["analysis"]["options"]["observation_times_s"] =
        serde_json::json!(public.samples.iter().map(|s| s.time_s).collect::<Vec<_>>());
    let observed = run(&serde_json::from_value(queried).unwrap()).unwrap();
    assert_same_accepted(&private, &observed);
    let output = observed.observations.unwrap();
    assert_eq!(output.info.reconstructed_samples, 0);
    assert_eq!(output.info.linear_solves, 0);
    assert_eq!(
        output.info.accepted_full_trajectory_sha256,
        circuit_simulator::observation::trajectory_hash(&public.samples)
    );
    assert_ne!(
        output.info.accepted_full_trajectory_sha256,
        output.info.accepted_public_trajectory_sha256
    );
    for (a, b) in public.samples.iter().zip(output.samples) {
        assert_eq!(a.time_s.to_bits(), b.time_s.to_bits());
        assert_eq!(
            a.values.iter().map(|v| v.to_bits()).collect::<Vec<_>>(),
            b.values.iter().map(|v| v.to_bits()).collect::<Vec<_>>()
        );
    }
    let mut public_queried = serde_json::to_value(public_request).unwrap();
    public_queried["analysis"]["options"]["observation_times_s"] =
        serde_json::json!([0.000123, 0.002345]);
    let public_observed = run(&serde_json::from_value(public_queried).unwrap()).unwrap();
    assert_same_accepted(&public, &public_observed);
    let info = public_observed.observations.unwrap().info;
    assert_eq!(
        info.accepted_full_trajectory_sha256,
        info.accepted_public_trajectory_sha256
    );
}
proptest::proptest! {
 #![proptest_config(proptest::test_runner::Config{cases:24,rng_seed:proptest::test_runner::RngSeed::Fixed(202612030987),..proptest::test_runner::Config::default()})]
 #[test]
 fn arbitrary_sorted_query_vectors_are_output_only(mut ticks in proptest::collection::vec(0u32..=500000,1..24)){
 ticks.sort_unstable();ticks.dedup();let times=ticks.iter().map(|t|*t as f64*1e-8).collect();let baseline=run(&request(None)).unwrap();let observed=run(&request(Some(times))).unwrap();assert_same_accepted(&baseline,&observed);proptest::prop_assert!(!observed.observations.unwrap().consistency.has_failures());
 }
}

#[test]
fn multiple_storage_nodes_preserve_original_source_order_and_current_orientation() {
    let mut value = serde_json::to_value(request(Some(vec![0.0012345, 0.0034567]))).unwrap();
    value["circuit"]["nodes"] = serde_json::json!(["0", "in", "out", "in2", "out2"]);
    let elements = value["circuit"]["elements"].as_array_mut().unwrap();
    elements.extend([
        serde_json::json!({"kind":"voltage","id":"V2","p":3,"n":0,"volts":3.}),
        serde_json::json!({"kind":"resistor","id":"R2","p":3,"n":4,"ohms":2.}),
        serde_json::json!({"kind":"capacitor","id":"C2","p":0,"n":4,"farads":2.}),
        serde_json::json!({"kind":"current","id":"I2","p":4,"n":0,"amps":0.5}),
    ]);
    let result = run(&serde_json::from_value(value).unwrap()).unwrap();
    assert_eq!(
        result
            .signals
            .iter()
            .map(|s| s.id.as_str())
            .collect::<Vec<_>>(),
        vec!["v(in)", "v(out)", "v(in2)", "v(out2)", "i(V1)", "i(V2)"]
    );
    let output = result.observations.unwrap();
    assert_eq!(output.info.storage_nodes, vec!["out", "out2"]);
    for sample in output.samples {
        let x = sample.values;
        assert!((x[0] - source(sample.time_s)).abs() < 1e-12);
        assert!((x[1] - cap(sample.time_s)).abs() < 5e-6);
        assert!((x[2] - 3.).abs() < 1e-12);
        assert!((x[3] - 2.).abs() < 1e-12);
        assert!((x[4] + x[0] - x[1]).abs() < 1e-12);
        assert!((x[5] + 0.5).abs() < 1e-12);
    }
}
#[test]
fn malformed_query_vectors_and_initial_state_refuse_without_partial_results() {
    use circuit_simulator::{api::Analysis, error::ErrorCode};
    for queries in [
        vec![],
        vec![0.001, 0.001],
        vec![0.002, 0.001],
        vec![-1e-9],
        vec![0.00500001],
        vec![f64::NAN],
        vec![f64::INFINITY],
    ] {
        let mut input = request(None);
        let Analysis::TransientConfigured { options } = &mut input.analysis else {
            unreachable!()
        };
        options.observation_times_s = Some(queries.clone());
        let failure = run(&input).unwrap_err();
        assert!(
            matches!(
                failure.code,
                ErrorCode::InvalidInput | ErrorCode::ResourceExhausted
            ),
            "{:?}:{}",
            queries,
            failure.message
        );
    }
    let mut input = request(Some(vec![0.0012]));
    let Analysis::TransientConfigured { options } = &mut input.analysis else {
        unreachable!()
    };
    options.initial_state = Some(vec![2., 2., 0.]);
    assert_eq!(run(&input).unwrap_err().code, ErrorCode::Unsupported);
}
