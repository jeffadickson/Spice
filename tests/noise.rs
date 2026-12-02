use circuit_simulator::api::{Request, run};
#[test]
fn public_noise_uses_per_copy_bias_and_returns_asd_and_rms() {
    let request: Request = serde_json::from_value(request_value()).unwrap();
    let result = serde_json::to_value(run(&request).unwrap()).unwrap();
    let noise = &result["noise"];
    assert_eq!(noise["representation"], "amplitude_density");
    assert_eq!(noise["input_unit"], "A");
    assert_eq!(noise["output_unit"], "V");
    let white = 4. * 1.38064852e-23 * 298.15 / 50.;
    let flicker = 2. * 1e-16 * 0.005_f64.powf(1.1) / ((1e-6 - 2e-8) * (10e-6 - 2e-8));
    for sample in noise["samples"].as_array().unwrap() {
        let f = sample["frequency_hz"].as_f64().unwrap();
        let expected = (white + flicker / f).sqrt();
        assert!((sample["input_density"].as_f64().unwrap() / expected - 1.).abs() < 1e-12);
        assert!((sample["output_density"].as_f64().unwrap() / (50. * expected) - 1.).abs() < 1e-12);
    }
    let rms = (white * 99000. + flicker * 100_f64.ln()).sqrt();
    assert!((noise["input_total"].as_f64().unwrap() / rms - 1.).abs() < 1e-12);
    assert!((noise["output_total"].as_f64().unwrap() / (50. * rms) - 1.).abs() < 1e-12);
}

fn request_value() -> serde_json::Value {
    serde_json::json!({"schema_version":"1","case_id":"thermal_flicker","backend":"lu","circuit":{"nodes":["0","out"],"elements":[{"kind":"resistor","id":"R1","p":1,"n":0,"ohms":50.},{"kind":"current","id":"I1","p":1,"n":0,"amps":0.01}]},"analysis":{"kind":"noise","frequencies_hz":[1000.,10000.,100000.],"output_p":1,"output_n":0,"input_source":"I1","resistors":[{"id":"R1","multiplicity":2.,"temperature_kelvin":298.15,"per_copy_ohms":100.,"length_m":1e-6,"width_m":10e-6,"short_m":1e-8,"narrow_m":1e-8,"length_exponent":1.,"width_exponent":1.,"flicker_coefficient":1e-16,"current_exponent":1.1,"frequency_exponent":1.}]}})
}
fn execute(value: serde_json::Value) -> serde_json::Value {
    let req: Request = serde_json::from_value(value).unwrap();
    serde_json::to_value(run(&req).unwrap()).unwrap()
}
fn relative(actual: f64, expected: f64) {
    assert!(
        (actual / expected - 1.).abs() < 2e-12,
        "actual={actual:e}, expected={expected:e}"
    );
}
#[test]
fn thermal_divider_has_voltage_referred_density_and_kelvin_scaling() {
    let mut v = request_value();
    v["circuit"] = serde_json::json!({"nodes":["0","out","supply"],"elements":[{"kind":"voltage","id":"Vin","p":2,"n":0,"volts":2.},{"kind":"resistor","id":"R1","p":2,"n":1,"ohms":100.},{"kind":"resistor","id":"R2","p":1,"n":0,"ohms":100.}]});
    let mut spec = v["analysis"]["resistors"][0].clone();
    spec["multiplicity"] = 1.into();
    spec["flicker_coefficient"] = 0.into();
    spec["temperature_kelvin"] = 300.into();
    let mut second = spec.clone();
    second["id"] = "R2".into();
    v["analysis"]["resistors"] = serde_json::json!([spec, second]);
    v["analysis"]["input_source"] = "Vin".into();
    let out = execute(v.clone());
    let expected = (4. * 1.38064852e-23 * 300. * 50_f64).sqrt();
    relative(
        out["noise"]["samples"][0]["output_density"]
            .as_f64()
            .unwrap(),
        expected,
    );
    relative(
        out["noise"]["samples"][0]["input_density"]
            .as_f64()
            .unwrap(),
        2. * expected,
    );
    assert_eq!(out["noise"]["input_unit"], "V");
    for spec in v["analysis"]["resistors"].as_array_mut().unwrap() {
        spec["temperature_kelvin"] = 600.into();
    }
    let doubled = execute(v);
    relative(
        doubled["noise"]["output_total"].as_f64().unwrap()
            / out["noise"]["output_total"].as_f64().unwrap(),
        2_f64.sqrt(),
    );
}
#[test]
fn multiplied_resistor_equals_independent_parallel_powers() {
    let v = request_value();
    let multiplied = execute(v.clone());
    let mut parallel = v;
    parallel["circuit"]["elements"][0]["ohms"] = 100.into();
    let mut second = parallel["circuit"]["elements"][0].clone();
    second["id"] = "R2".into();
    parallel["circuit"]["elements"]
        .as_array_mut()
        .unwrap()
        .push(second);
    parallel["analysis"]["resistors"][0]["multiplicity"] = 1.into();
    let mut second = parallel["analysis"]["resistors"][0].clone();
    second["id"] = "R2".into();
    parallel["analysis"]["resistors"]
        .as_array_mut()
        .unwrap()
        .push(second);
    let parallel = execute(parallel);
    for key in ["input_total", "output_total"] {
        relative(
            parallel["noise"][key].as_f64().unwrap(),
            multiplied["noise"][key].as_f64().unwrap(),
        );
    }
}
#[test]
fn white_and_flicker_are_integrated_separately_and_other_inputs_are_zero() {
    let mut v = request_value();
    v["analysis"]["resistors"][0]["flicker_coefficient"] = serde_json::json!(1e-27);
    let mut other = v["circuit"]["elements"][1].clone();
    other["id"] = "I2".into();
    other["amps"] = serde_json::json!(0.03);
    v["circuit"]["elements"].as_array_mut().unwrap().push(other);
    let out = execute(v);
    let white = 4. * 1.38064852e-23 * 298.15 / 50.;
    let coefficient = 2. * 1e-27 * 0.02_f64.powf(1.1) / (0.98e-6 * 9.98e-6);
    relative(
        out["noise"]["input_total"].as_f64().unwrap(),
        (white * 99000. + coefficient * 100_f64.ln()).sqrt(),
    );
}
#[test]
fn invalid_inventory_geometry_and_frequency_refuse_atomically() {
    for mutation in 0..7 {
        let mut v = request_value();
        match mutation {
            0 => v["analysis"]["resistors"] = serde_json::json!([]),
            1 => v["analysis"]["resistors"][0]["id"] = "missing".into(),
            2 => v["analysis"]["resistors"][0]["short_m"] = serde_json::json!(0.5e-6),
            3 => v["analysis"]["resistors"][0]["multiplicity"] = 3.into(),
            4 => v["analysis"]["resistors"][0]["temperature_kelvin"] = 0.into(),
            5 => v["analysis"]["frequencies_hz"] = serde_json::json!([1., 1.]),
            _ => v["analysis"]["frequencies_hz"] = serde_json::json!([0., 1.]),
        };
        let req: Request = serde_json::from_value(v).unwrap();
        assert_eq!(
            run(&req).unwrap_err().code,
            circuit_simulator::error::ErrorCode::InvalidInput
        );
    }
}
#[test]
fn zero_input_transfer_and_unqualified_model_noise_never_become_zero_spectra() {
    let mut v = request_value();
    v["circuit"]["nodes"]
        .as_array_mut()
        .unwrap()
        .push("isolated".into());
    v["circuit"]["elements"]
        .as_array_mut()
        .unwrap()
        .push(serde_json::json!({"kind":"voltage","id":"Vin","p":2,"n":0,"volts":1.}));
    v["analysis"]["input_source"] = "Vin".into();
    let req: Request = serde_json::from_value(v).unwrap();
    assert_eq!(
        run(&req).unwrap_err().code,
        circuit_simulator::error::ErrorCode::Unsupported
    );
    for element in [
        serde_json::json!({"kind":"capacitor","id":"C","p":1,"n":0,"farads":1e-9}),
        serde_json::json!({"kind":"diode","id":"D","p":1,"n":0,"saturation_amps":1e-12,"thermal_volts":0.026}),
        serde_json::json!({"kind":"vbic","id":"Q","p":1,"n":0,"base":1,"substrate":0,"internal_nodes":[],"model":{"polarity":1,"temperature_celsius":27.,"gmin_siemens":1e-12,"model_parameters":{},"instance_parameters":{},"internal_node_names":[]}}),
    ] {
        let mut v = request_value();
        v["circuit"]["elements"]
            .as_array_mut()
            .unwrap()
            .push(element);
        let req: Request = serde_json::from_value(v).unwrap();
        assert_eq!(
            run(&req).unwrap_err().code,
            circuit_simulator::error::ErrorCode::Unsupported
        );
    }
}
proptest::proptest! {
    #![proptest_config(proptest::test_runner::Config{cases:64,rng_seed:proptest::test_runner::RngSeed::Fixed(202612022204),..Default::default()})]
    #[test]
    fn thermal_variance_obeys_positive_resistance_temperature_bandwidth(ohms in 1_f64..1e5,temp in 200_f64..500.,low in 1_f64..1e4,ratio in 1.01_f64..100.){
        let mut v=request_value();v["circuit"]["elements"][0]["ohms"]=serde_json::json!(ohms);let spec=&mut v["analysis"]["resistors"][0];spec["multiplicity"]=1.into();spec["per_copy_ohms"]=serde_json::json!(ohms);spec["temperature_kelvin"]=serde_json::json!(temp);spec["flicker_coefficient"]=0.into();v["analysis"]["frequencies_hz"]=serde_json::json!([low,low*ratio]);let result=execute(v);let expected=(4.*1.38064852e-23*temp*ohms*low*(ratio-1.)).sqrt();proptest::prop_assert!((result["noise"]["output_total"].as_f64().unwrap()/expected-1.).abs()<2e-12);
    }
}
#[test]
fn nonfinite_typed_requests_and_unrepresentable_omega_refuse() {
    for variant in 0..5 {
        let mut request: Request = serde_json::from_value(request_value()).unwrap();
        let circuit_simulator::api::Analysis::Noise {
            frequencies_hz,
            resistors,
            ..
        } = &mut request.analysis
        else {
            unreachable!()
        };
        match variant {
            0 => frequencies_hz[1] = f64::NAN,
            1 => frequencies_hz[2] = f64::MAX,
            2 => resistors[0].flicker_coefficient = f64::INFINITY,
            3 => resistors[0].short_m = f64::NEG_INFINITY,
            _ => resistors[0].frequency_exponent = f64::NAN,
        };
        assert_eq!(
            run(&request).unwrap_err().code,
            circuit_simulator::error::ErrorCode::InvalidInput
        );
    }
}
#[test]
fn a_nonwhite_power_law_integrates_to_its_independent_antiderivative() {
    let mut v = request_value();
    v["analysis"]["resistors"][0]["frequency_exponent"] = 2.into();
    let result = execute(v);
    let white = 4. * 1.38064852e-23 * 298.15 / 50.;
    let coefficient = 2. * 1e-16 * 0.005_f64.powf(1.1) / (0.98e-6 * 9.98e-6);
    relative(
        result["noise"]["input_total"].as_f64().unwrap(),
        (white * 99000. + coefficient * (1. / 1000. - 1. / 100000.)).sqrt(),
    );
}
#[test]
fn selected_provider_work_is_counted_and_bad_complex_candidates_are_rejected() {
    use circuit_simulator::{
        backend::DenseLu,
        linalg::{LinearSolver, Matrix},
    };
    use num_complex::Complex64;
    use std::sync::atomic::{AtomicUsize, Ordering};
    struct Count {
        real: AtomicUsize,
        complex: AtomicUsize,
        bad: bool,
    }
    impl LinearSolver for Count {
        fn name(&self) -> &'static str {
            "counted_lu"
        }
        fn solve(&self, a: &Matrix, b: &[f64]) -> circuit_simulator::error::SimResult<Vec<f64>> {
            self.real.fetch_add(1, Ordering::Relaxed);
            DenseLu.solve(a, b)
        }
        fn solve_complex_rhs(
            &self,
            a: &Matrix,
            im: &Matrix,
            b: &[Complex64],
        ) -> circuit_simulator::error::SimResult<Vec<Complex64>> {
            self.complex.fetch_add(1, Ordering::Relaxed);
            let mut x = DenseLu.solve_complex_rhs(a, im, b)?;
            if self.bad {
                x[0].re += 1.;
            }
            Ok(x)
        }
    }
    let request: Request = serde_json::from_value(request_value()).unwrap();
    let plan = circuit_simulator::compile::compile(&request.circuit).unwrap();
    let circuit_simulator::api::Analysis::Noise {
        frequencies_hz,
        output_p,
        output_n,
        input_source,
        mut resistors,
    } = request.analysis
    else {
        unreachable!()
    };
    for bad in [false, true] {
        let solver = Count {
            real: 0.into(),
            complex: 0.into(),
            bad,
        };
        let result = circuit_simulator::noise::run(
            &plan,
            &frequencies_hz,
            output_p,
            output_n,
            &input_source,
            &resistors,
            &solver,
        );
        assert_eq!(solver.real.load(Ordering::Relaxed), 1);
        if bad {
            assert_eq!(
                result.unwrap_err().code,
                circuit_simulator::error::ErrorCode::NumericalFailure
            );
            assert_eq!(solver.complex.load(Ordering::Relaxed), 1);
        } else {
            let result = result.unwrap();
            assert_eq!(result.complex_solves, 6);
            assert_eq!(solver.complex.load(Ordering::Relaxed), 6);
        }
    }
    let solver = Count {
        real: 0.into(),
        complex: 0.into(),
        bad: false,
    };
    resistors[0].temperature_kelvin = f64::NAN;
    assert!(
        circuit_simulator::noise::run(
            &plan,
            &frequencies_hz,
            output_p,
            output_n,
            &input_source,
            &resistors,
            &solver
        )
        .is_err()
    );
    assert_eq!(solver.real.load(Ordering::Relaxed), 0);
    assert_eq!(solver.complex.load(Ordering::Relaxed), 0);
}
