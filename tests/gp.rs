use circuit_simulator::{api, error::ErrorCode};
fn request() -> api::Request {
    serde_json::from_value(serde_json::json!({"schema_version":"1","case_id":"gp-series","backend":"lu","circuit":{"nodes":["0","c","b","cp","bp","ep"],"elements":[{"kind":"voltage","id":"vc","p":1,"n":0,"volts":1.5},{"kind":"voltage","id":"vb","p":2,"n":0,"volts":0.75},{"kind":"gummel_poon","id":"q","p":1,"n":0,"base":2,"substrate":0,"internal_nodes":[3,4,5],"model":{"polarity":1,"temperature_celsius":27.0,"gmin_siemens":1e-12,"model_parameters":{"is":1e-14,"bf":150.0,"br":4.0,"ikf":0.1,"ikr":0.2,"ise":1e-14,"ne":1.7,"isc":1e-14,"nc":2.0,"vaf":100.0,"var":20.0,"nk":0.9,"rb":2.0,"rbm":2.0,"rc":1.0,"re":0.1},"instance_parameters":{"area":1.7,"m":2.0},"internal_node_names":["collCX","base","emitter"]}}]},"analysis":{"kind":"operating_point"}})).expect("typed GP wire must deserialize")
}
#[test]
fn wire_and_internal_ownership_are_validated_without_loading_module() {
    let r = request();
    r.circuit.validate().unwrap();
    let mut v = serde_json::to_value(&r).unwrap();
    v["circuit"]["elements"][2]["internal_nodes"][0] = serde_json::json!(2);
    let bad: api::Request = serde_json::from_value(v).unwrap();
    assert_eq!(
        bad.circuit.validate().unwrap_err().code,
        ErrorCode::InvalidInput
    );
}
#[test]
#[ignore = "requires trusted GP provider"]
fn full_node_newton_currents_and_power_are_physical() {
    let r = request();
    let result = api::run(&r).unwrap();
    assert!(
        !result.consistency.has_failures(),
        "{:?}",
        result.consistency
    );
    let x = &result.samples[0].values;
    assert!(
        x[2] < 1.5 && x[3] < 0.75 && x[4] > 0.,
        "internal drops: {x:?}"
    );
    assert!(
        result
            .diagnostics
            .iter()
            .any(|d| d.code == "device_model_lineage" && d.message.contains("Gummel"))
    );
}
#[test]
#[ignore = "requires trusted GP provider"]
fn variable_base_resistance_is_not_admitted_as_true_jacobian() {
    let mut v = serde_json::to_value(request()).unwrap();
    v["circuit"]["elements"][2]["model"]["model_parameters"]["rbm"] = serde_json::json!(0.1);
    let r: api::Request = serde_json::from_value(v).unwrap();
    assert_eq!(api::run(&r).unwrap_err().code, ErrorCode::Unsupported);
}
#[test]
#[ignore = "requires trusted GP provider"]
fn unqualified_dynamics_refuse_instead_of_zero_charge() {
    let mut r = request();
    r.analysis = api::Analysis::Ac {
        frequencies_hz: vec![1.],
        source_phasors: vec![],
    };
    assert_eq!(api::run(&r).unwrap_err().code, ErrorCode::Unsupported);
}
#[test]
fn raw_and_case_duplicate_scalar_keys_cannot_be_erased_by_maps() {
    for fields in ["\"bf\":1.0,\"bf\":2.0", "\"bf\":1.0,\"BF\":2.0"] {
        let text = format!(
            "{{\"polarity\":1,\"temperature_celsius\":27.0,\"gmin_siemens\":1e-12,\"model_parameters\":{{{fields}}},\"instance_parameters\":{{}},\"internal_node_names\":[]}}"
        );
        assert!(serde_json::from_str::<circuit_simulator::gp::Model>(&text).is_err());
    }
}
#[test]
#[ignore = "requires trusted GP provider"]
fn seeded_dc_biases_obey_independent_series_current_and_power_laws() {
    use proptest::{
        prelude::*,
        test_runner::{Config, RngSeed, TestRunner},
    };
    let mut runner = TestRunner::new(Config {
        cases: 32,
        rng_seed: RngSeed::Fixed(2026120301),
        failure_persistence: None,
        ..Default::default()
    });
    runner
        .run(&(0.4f64..2.0, 0.02f64..0.72), |(collector, base)| {
            let mut r = request();
            if let circuit_simulator::circuit::Element::Voltage { volts, .. } =
                &mut r.circuit.elements[0]
            {
                *volts = collector;
            }
            if let circuit_simulator::circuit::Element::Voltage { volts, .. } =
                &mut r.circuit.elements[1]
            {
                *volts = base;
            }
            let result = api::run(&r).unwrap();
            let plan = circuit_simulator::compile::compile(&r.circuit).unwrap();
            let x = &result.samples[0].values;
            let ic = -x[plan.branch_index("vc").unwrap()];
            let ib = -x[plan.branch_index("vb").unwrap()];
            prop_assert!((ic - (collector - x[2]) * 3.4).abs() < 1e-10 + 1e-6 * ic.abs());
            prop_assert!((ib - (base - x[3]) * 1.7).abs() < 1e-10 + 1e-6 * ib.abs());
            let power = circuit_simulator::power::dc_power(&plan, x).unwrap();
            prop_assert!(power.sum_absorbed_w.abs() < 1e-9);
            prop_assert!(
                power
                    .devices
                    .iter()
                    .find(|d| d.id == "q")
                    .unwrap()
                    .absorbed_w
                    .is_finite()
            );
            prop_assert!(!result.consistency.has_failures());
            Ok(())
        })
        .unwrap();
}
#[cfg(feature = "intel-opencl")]
#[test]
#[ignore = "requires trusted GP provider and actual Intel device"]
fn complete_gp_series_circuit_matches_selected_cpu_and_intel_backends() {
    let r = request();
    let expected = api::run(&r).unwrap();
    for backend in ["faer", "intel"] {
        let mut request = r.clone();
        request.backend = backend.into();
        let actual = api::run(&request).unwrap();
        assert!(!actual.consistency.has_failures());
        for (a, b) in expected.samples[0]
            .values
            .iter()
            .zip(&actual.samples[0].values)
        {
            assert!(
                (a - b).abs() < 1e-9 + 1e-7 * a.abs(),
                "{backend}: {a} != {b}"
            );
        }
    }
    spice_intel_host::shutdown().unwrap();
}
#[test]
#[ignore = "requires trusted GP provider"]
fn aliased_ground_terminals_retain_nonzero_substrate_current() {
    let mut wire = serde_json::to_value(request()).unwrap();
    wire["circuit"]["elements"][2]["model"]["model_parameters"]["iss"] = serde_json::json!(1e-4);
    let r: api::Request = serde_json::from_value(wire).unwrap();
    let result = api::run(&r).unwrap();
    let x = &result.samples[0].values;
    let model_wire = serde_json::to_value(&r.circuit.elements[2]).unwrap();
    let model = &model_wire["model"];
    let mut parameters = vec![];
    for (scope, key) in [
        (spice_gp_host::Scope::Model, "model_parameters"),
        (spice_gp_host::Scope::Instance, "instance_parameters"),
    ] {
        for (name, value) in model[key].as_object().unwrap() {
            parameters.push(spice_gp_host::Parameter {
                scope,
                name: name.clone(),
                value: spice_gp_host::Value::CatalogNumber(value.as_f64().unwrap()),
            });
        }
    }
    let direct = spice_gp_host::Model::new(1, &parameters, 27., 1e-12).unwrap();
    let local = [x[0], x[1], 0., 0., x[2], x[3], x[4]];
    let f = direct.evaluate(&local).unwrap().currents;
    assert!(
        f[3].abs() > 1e-5,
        "nonzero substrate current required: {f:?}"
    );
    assert!(!result.consistency.has_failures());
    let ground = result
        .consistency
        .checks
        .iter()
        .find(|c| c.id == "kcl:0")
        .expect("ground KCL included");
    assert_eq!(ground.status, circuit_simulator::audit::CheckStatus::Passed);
    let plan = circuit_simulator::compile::compile(&r.circuit).unwrap();
    let mut corrupted = x.clone();
    corrupted[plan.branch_index("vc").unwrap()] -= f[3];
    let report =
        circuit_simulator::audit::dc(&r.circuit, &corrupted, Default::default(), None).unwrap();
    assert!(
        report.has_failures(),
        "omitting resolved substrate current must fail physical KCL"
    );
}
#[test]
#[ignore = "requires trusted GP provider"]
fn two_gp_devices_sharing_public_terminals_keep_private_nodes_and_multiplicity() {
    let single = request();
    let before = api::run(&single).unwrap();
    let one = circuit_simulator::compile::compile(&single.circuit).unwrap();
    let mut parallel = single.clone();
    let mut second = parallel.circuit.elements[2].clone();
    if let circuit_simulator::circuit::Element::GummelPoon {
        id, internal_nodes, ..
    } = &mut second
    {
        *id = "q2".into();
        *internal_nodes = vec![
            circuit_simulator::ids::NodeId(6),
            circuit_simulator::ids::NodeId(7),
            circuit_simulator::ids::NodeId(8),
        ];
    }
    parallel
        .circuit
        .nodes
        .extend(["cp2".into(), "bp2".into(), "ep2".into()]);
    parallel.circuit.elements.push(second);
    let after = api::run(&parallel).unwrap();
    let two = circuit_simulator::compile::compile(&parallel.circuit).unwrap();
    for source in ["vc", "vb"] {
        let a = before.samples[0].values[one.branch_index(source).unwrap()];
        let b = after.samples[0].values[two.branch_index(source).unwrap()];
        assert!((2. * a - b).abs() < 1e-10 + 1e-7 * b.abs());
    }
    assert!(!after.consistency.has_failures());
    let p = circuit_simulator::power::dc_power(&two, &after.samples[0].values).unwrap();
    assert!(p.sum_absorbed_w.abs() < 1e-9);
    assert_eq!(
        p.devices
            .iter()
            .filter(|d| d.id == "q" || d.id == "q2")
            .count(),
        2
    );
}
#[test]
#[ignore = "requires trusted GP provider"]
fn pnp_whole_circuit_preserves_polarity_power_and_backend_identity() {
    let mut wire = serde_json::to_value(request()).unwrap();
    wire["circuit"]["elements"][0]["volts"] = serde_json::json!(-1.5);
    wire["circuit"]["elements"][1]["volts"] = serde_json::json!(-0.75);
    wire["circuit"]["elements"][2]["model"]["polarity"] = serde_json::json!(-1);
    let mut r: api::Request = serde_json::from_value(wire).unwrap();
    let mut reference: Option<Vec<f64>> = None;
    for backend in ["lu", "faer"] {
        r.backend = backend.into();
        let result = api::run(&r).unwrap();
        let selected = circuit_simulator::registry::BackendRegistry::reference()
            .get(backend)
            .unwrap();
        assert_eq!(result.backend.id, selected.capabilities().id);
        assert!(!result.consistency.has_failures());
        let plan = circuit_simulator::compile::compile(&r.circuit).unwrap();
        let x = &result.samples[0].values;
        let power = circuit_simulator::power::dc_power(&plan, x).unwrap();
        assert!(power.sum_absorbed_w.abs() < 1e-9);
        assert!(
            power
                .devices
                .iter()
                .find(|d| d.id == "q")
                .unwrap()
                .absorbed_w
                > 0.
        );
        if let Some(ref before) = reference {
            for (a, b) in x.iter().zip(before) {
                assert!((a - b).abs() < 1e-10 + 1e-7 * a.abs());
            }
        }
        reference = Some(x.clone());
    }
}
