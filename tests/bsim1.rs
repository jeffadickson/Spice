use circuit_simulator::{api, error::ErrorCode};
fn request() -> api::Request {
    serde_json::from_value(serde_json::json!({"schema_version":"1","case_id":"bsim1-full-series","backend":"lu","circuit":{"nodes":["0","d","g","m#drain","m#source"],"elements":[{"kind":"voltage","id":"vd","p":1,"n":0,"volts":1.0},{"kind":"voltage","id":"vg","p":2,"n":0,"volts":1.0},{"kind":"bsim1","id":"m","p":1,"n":0,"gate":2,"bulk":0,"internal_nodes":[3,4],"model":{"polarity":1,"temperature_celsius":27.0,"gmin_siemens":1e-12,"model_parameters":{"rsh":35.0,"muz":500.0,"tox":0.03,"vfb":-1.0,"phi":0.8,"k1":0.5},"instance_parameters":{"w":1e-5,"l":1e-6},"internal_node_names":["drain","source"]}}]},"analysis":{"kind":"operating_point"}})).unwrap()
}
#[test]
#[ignore = "requires trusted BSIM1 provider"]
fn actual_rust_newton_solves_both_series_nodes_and_audits_all_nodes() {
    let result = api::run(&request()).unwrap();
    assert!(!result.consistency.has_failures());
    let identity = result
        .diagnostics
        .iter()
        .find(|d| d.code == "device_model_lineage")
        .expect("actual source lineage required");
    assert_eq!(identity.severity, "info");
    assert_eq!(identity.subject, "m");
    assert!(identity.message.contains("BSIM1"));
    assert!(
        result.samples[0].values[2] < 1. && result.samples[0].values[3] > 0.,
        "nonzero series drops required: {:?}",
        result.samples[0].values
    );
}
#[test]
fn collapsed_internal_nodes_are_invalid_before_provider_dispatch() {
    let mut r = request();
    if let circuit_simulator::circuit::Element::Bsim1 { internal_nodes, .. } =
        &mut r.circuit.elements[2]
    {
        internal_nodes[0] = circuit_simulator::ids::NodeId(2);
    }
    assert_eq!(
        r.circuit.validate().unwrap_err().code,
        ErrorCode::InvalidInput
    );
}
#[test]
#[ignore = "requires trusted BSIM1 provider"]
fn ac_is_explicitly_refused_not_zero_charge() {
    let mut r = request();
    r.analysis = api::Analysis::Ac {
        frequencies_hz: vec![1.],
        source_phasors: vec![],
    };
    assert_eq!(api::run(&r).unwrap_err().code, ErrorCode::Unsupported);
}
#[test]
fn public_dynamic_audits_do_not_claim_missing_bsim1_charge() {
    use circuit_simulator::{
        ac::AcSample,
        audit,
        configured::{Method, TransientConfig},
        transient::Sample,
    };
    let r = request();
    let config = TransientConfig {
        method: Method::Trapezoidal,
        ..Default::default()
    };
    let before = Sample {
        time_s: 0.,
        values: vec![0.; 6],
    };
    let after = Sample {
        time_s: 1e-6,
        values: vec![0.; 6],
    };
    let report =
        audit::configured_step(&r.circuit, &before, &after, &config, Default::default()).unwrap();
    assert!(
        report
            .checks
            .iter()
            .all(|c| c.status == audit::CheckStatus::NotChecked)
    );
    let ac = AcSample {
        frequency_hz: 1.,
        values: (0..6)
            .map(|_| circuit_simulator::ac::ComplexValue { real: 0., imag: 0. })
            .collect(),
    };
    let report = audit::ac(&r.circuit, &ac, &[], Default::default()).unwrap();
    assert!(
        report
            .checks
            .iter()
            .all(|c| c.status == audit::CheckStatus::NotChecked)
    );
}
#[test]
#[ignore = "requires trusted BSIM1 provider"]
fn seeded_full_node_biases_preserve_physical_audits_and_forced_terminals() {
    use proptest::{
        prelude::*,
        test_runner::{Config, RngSeed, TestRunner},
    };
    let mut runner = TestRunner::new(Config {
        cases: 32,
        rng_seed: RngSeed::Fixed(2026120211),
        failure_persistence: None,
        ..Default::default()
    });
    runner
        .run(&(0.01f64..1.2, 0.01f64..1.2), |(drain, gate)| {
            let mut r = request();
            if let circuit_simulator::circuit::Element::Voltage { volts, .. } =
                &mut r.circuit.elements[0]
            {
                *volts = drain;
            }
            if let circuit_simulator::circuit::Element::Voltage { volts, .. } =
                &mut r.circuit.elements[1]
            {
                *volts = gate;
            }
            let result = api::run(&r).unwrap();
            prop_assert!(!result.consistency.has_failures());
            prop_assert!((result.samples[0].values[0] - drain).abs() < 1e-8);
            prop_assert!((result.samples[0].values[1] - gate).abs() < 1e-8);
            Ok(())
        })
        .unwrap();
}
#[cfg(feature = "intel-opencl")]
#[test]
#[ignore = "requires real Intel and BSIM1 provider"]
fn actual_full_series_circuit_matches_both_cpu_providers_on_intel() {
    let r = request();
    let cpu = api::run(&r).unwrap();
    for backend in ["faer", "intel"] {
        let mut compared = r.clone();
        compared.backend = backend.into();
        let result = api::run(&compared).unwrap();
        assert!(!result.consistency.has_failures());
        for (a, b) in cpu.samples[0].values.iter().zip(&result.samples[0].values) {
            assert!(
                (a - b).abs() <= 1e-10 + 1e-8 * a.abs(),
                "{backend}: {a} != {b}"
            );
        }
        assert_eq!(
            result
                .diagnostics
                .iter()
                .find(|d| d.code == "device_model_lineage")
                .unwrap()
                .message,
            cpu.diagnostics
                .iter()
                .find(|d| d.code == "device_model_lineage")
                .unwrap()
                .message
        );
    }
    spice_intel_host::shutdown().unwrap();
}

#[test]
fn private_series_nodes_cannot_be_shared_with_other_elements() {
    let mut r = request();
    r.circuit
        .elements
        .push(circuit_simulator::circuit::Element::Resistor {
            id: "leak".into(),
            p: circuit_simulator::ids::NodeId(3),
            n: circuit_simulator::ids::NodeId(0),
            ohms: 1e6,
        });
    assert_eq!(
        r.circuit.validate().unwrap_err().code,
        ErrorCode::InvalidInput
    );
}
