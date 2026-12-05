#![recursion_limit = "256"]
use circuit_simulator::{api, error::ErrorCode};
fn request() -> api::Request {
    let internal = [
        "collector",
        "base",
        "emitter",
        "substrate",
        "collCI",
        "baseBP",
        "baseBI",
        "xf1",
        "xf2",
    ];
    let mut names = vec!["0", "c", "b"];
    names.extend(internal);
    serde_json::from_value(serde_json::json!({"schema_version":"1","case_id":"vbic-full-node","backend":"faer","circuit":{"nodes":names,"elements":[{"kind":"voltage","id":"vc","p":1,"n":0,"volts":1.0},{"kind":"voltage","id":"vb","p":2,"n":0,"volts":0.65},{"kind":"vbic","id":"q","p":1,"n":0,"base":2,"substrate":0,"internal_nodes":[3,4,5,6,7,8,9,10,11],"model":{"polarity":1,"temperature_celsius":27.0,"gmin_siemens":1e-12,"model_parameters":{"is":1e-16,"rcx":10.,"rci":60.,"rbx":10.,"rbi":40.,"re":2.,"rs":20.,"rbp":40.,"td":2e-11,"cje":1e-12,"cjc":2e-12,"cjep":3e-12,"cjcp":4e-12,"cbeo":5e-13,"cbco":7e-13,"tf":1e-11,"tr":1e-10,"qco":1e-12,"gamm":2e-11,"isp":1e-16,"qtf":0.2,"wsp":0.4,"vef":100.,"ver":50.},"instance_parameters":{},"internal_node_names":internal}}]},"analysis":{"kind":"operating_point"}})).unwrap()
}
#[test]
#[ignore = "requires explicitly selected trusted VBIC provider and artifact logs"]
fn legacy_module_keeps_dc_and_explicitly_refuses_missing_or_bad_charge_extension() {
    let r = request();
    assert!(api::run(&r).is_ok());
    let mut ac = r.clone();
    ac.analysis = api::Analysis::Ac {
        frequencies_hz: vec![1e6],
        source_phasors: vec![],
    };
    assert_eq!(api::run(&ac).unwrap_err().code, ErrorCode::Unsupported);
    assert!(
        api::run(&r).is_ok(),
        "bad or absent QC must preserve subsequent legacy DC"
    );
}
#[test]
#[ignore = "requires trusted full-node QC provider"]
fn complete_charge_extension_enables_full_node_ac_but_refuses_uic() {
    let mut r = request();
    r.analysis = api::Analysis::Ac {
        frequencies_hz: vec![1e3, 1e6, 1e9],
        source_phasors: vec![
            api::AcSourcePhasor {
                id: "vc".into(),
                real: 0.,
                imag: 0.,
            },
            api::AcSourcePhasor {
                id: "vb".into(),
                real: 0.001,
                imag: 0.,
            },
        ],
    };
    let result = api::run(&r).expect("full QC AC");
    assert_eq!(result.ac_samples.len(), 3);
    assert!(!result.consistency.has_failures());
    assert!(result.consistency.checks.iter().any(|c| c.id == "kcl:c"));
    r.analysis = api::Analysis::TransientConfigured {
        options: circuit_simulator::configured::TransientConfig {
            stop_s: 1e-6,
            max_step_s: 1e-8,
            initial_state: Some(vec![0.; 13]),
            ..Default::default()
        },
    };
    assert_eq!(api::run(&r).unwrap_err().code, ErrorCode::Unsupported);
}

#[derive(Default)]
struct CountedLu {
    real: std::sync::atomic::AtomicUsize,
    complex: std::sync::atomic::AtomicUsize,
}
impl circuit_simulator::linalg::LinearSolver for CountedLu {
    fn name(&self) -> &'static str {
        "counted_vbic_ac"
    }
    fn solve(
        &self,
        a: &circuit_simulator::linalg::Matrix,
        b: &[f64],
    ) -> circuit_simulator::error::SimResult<Vec<f64>> {
        self.real.fetch_add(1, std::sync::atomic::Ordering::SeqCst);
        circuit_simulator::linalg::LinearSolver::solve(&circuit_simulator::backend::DenseLu, a, b)
    }
    fn solve_complex_rhs(
        &self,
        a: &circuit_simulator::linalg::Matrix,
        b: &circuit_simulator::linalg::Matrix,
        rhs: &[num_complex::Complex64],
    ) -> circuit_simulator::error::SimResult<Vec<num_complex::Complex64>> {
        self.complex
            .fetch_add(1, std::sync::atomic::Ordering::SeqCst);
        circuit_simulator::linalg::LinearSolver::solve_complex_rhs(
            &circuit_simulator::backend::DenseLu,
            a,
            b,
            rhs,
        )
    }
}
#[test]
#[ignore = "requires trusted QC provider"]
fn incremental_stamps_and_accounting_share_one_retained_operating_point() {
    use std::sync::{Arc, atomic::Ordering};
    let mut r = request();
    let reference = CountedLu::default();
    circuit_simulator::dc::operating_point(
        &circuit_simulator::compile::compile(&r.circuit).unwrap(),
        &reference,
    )
    .unwrap();
    r.backend = "counted".into();
    r.analysis = api::Analysis::Ac {
        frequencies_hz: vec![1e3, 1e6, 1e9],
        source_phasors: vec![
            api::AcSourcePhasor {
                id: "vc".into(),
                real: 0.,
                imag: 0.,
            },
            api::AcSourcePhasor {
                id: "vb".into(),
                real: 0.001,
                imag: 0.,
            },
        ],
    };
    let solver = Arc::new(CountedLu::default());
    let mut registry = circuit_simulator::registry::BackendRegistry::default();
    registry.register("counted", solver.clone()).unwrap();
    let result = api::run_with_registry(&r, &registry).unwrap();
    assert!(!result.consistency.has_failures());
    assert_eq!(
        solver.real.load(Ordering::SeqCst),
        reference.real.load(Ordering::SeqCst),
        "audit and derived observations cannot rerun the bias solve"
    );
    assert_eq!(solver.complex.load(Ordering::SeqCst), 3);
    for name in ["xf1", "xf2"] {
        let check = result
            .consistency
            .checks
            .iter()
            .find(|c| c.id == format!("device_state:{name}"))
            .unwrap();
        assert_eq!(check.unit, "1");
        assert_eq!(check.status, circuit_simulator::audit::CheckStatus::Passed);
        assert!(
            !result
                .consistency
                .checks
                .iter()
                .any(|c| c.id == format!("kcl:{name}"))
        );
    }
}

#[cfg(feature = "intel-opencl")]
#[test]
#[ignore = "requires trusted QC and actual Intel provider; isolated qualified process"]
fn actual_intel_complete_local_ac_states_match_cpu_without_substitution() {
    struct Session;
    impl Drop for Session {
        fn drop(&mut self) {
            spice_intel_host::shutdown().unwrap();
        }
    }
    let _session = Session;
    let mut r = request();
    r.analysis = api::Analysis::Ac {
        frequencies_hz: vec![1e3, 1e6, 1e9],
        source_phasors: vec![
            api::AcSourcePhasor {
                id: "vc".into(),
                real: 0.,
                imag: 0.,
            },
            api::AcSourcePhasor {
                id: "vb".into(),
                real: 0.001,
                imag: 0.,
            },
        ],
    };
    let cpu = api::run(&r).unwrap();
    r.backend = "intel".into();
    let gpu = api::run(&r).unwrap();
    assert!(gpu.backend.gpu);
    assert_eq!(gpu.backend.placement, "gpu");
    assert!(!gpu.consistency.has_failures());
    for (a, b) in cpu.ac_samples.iter().zip(&gpu.ac_samples) {
        for (i, (x, y)) in a.values.iter().zip(&b.values).enumerate() {
            let abs = if gpu.signals[i].unit == "V" {
                1e-8
            } else {
                1e-9
            };
            let x = num_complex::Complex64::new(x.real, x.imag);
            let y = num_complex::Complex64::new(y.real, y.imag);
            assert!((x - y).norm() <= abs + 1e-8 * x.norm());
        }
    }
}

#[test]
#[ignore = "requires trusted QC provider"]
fn mixed_unqualified_family_does_not_claim_missing_bias_or_passed_accounting() {
    let mut value = serde_json::to_value(request()).unwrap();
    value["circuit"]["elements"].as_array_mut().unwrap().push(serde_json::json!({"kind":"diode","id":"other","p":2,"n":0,"saturation_amps":1e-20,"thermal_volts":0.02585}));
    let mut r: api::Request = serde_json::from_value(value).unwrap();
    r.analysis = api::Analysis::Ac {
        frequencies_hz: vec![1e6],
        source_phasors: vec![
            api::AcSourcePhasor {
                id: "vc".into(),
                real: 0.,
                imag: 0.,
            },
            api::AcSourcePhasor {
                id: "vb".into(),
                real: 0.001,
                imag: 0.,
            },
        ],
    };
    let result = api::run(&r).unwrap();
    let check = result
        .consistency
        .checks
        .iter()
        .find(|c| c.id == "independent_physical_audit")
        .unwrap();
    assert_eq!(
        check.status,
        circuit_simulator::audit::CheckStatus::NotChecked
    );
    assert!(check.reason.as_ref().unwrap().contains("unqualified"));
    assert!(!check.reason.as_ref().unwrap().contains("not retained"));
}

fn loaded_request(polarity: i32) -> api::Request {
    use circuit_simulator::{circuit::Element, ids::NodeId};
    let mut r = request();
    let supply = NodeId(r.circuit.nodes.len());
    r.circuit.nodes.push("vcc".into());
    if let Element::Voltage { p, volts, .. } = &mut r.circuit.elements[0] {
        *p = supply;
        *volts *= f64::from(polarity);
    }
    if let Element::Voltage { volts, .. } = &mut r.circuit.elements[1] {
        *volts *= f64::from(polarity);
    }
    r.circuit.elements.push(Element::Resistor {
        id: "Rload".into(),
        p: supply,
        n: NodeId(1),
        ohms: 1000.,
    });
    let mut value = serde_json::to_value(r).unwrap();
    value["circuit"]["elements"][2]["model"]["polarity"] = serde_json::json!(polarity);
    value["circuit"]["elements"][2]["model"]["model_parameters"]["rth"] = serde_json::json!(300.);
    value["circuit"]["elements"][2]["model"]["instance_parameters"]["m"] = serde_json::json!(2.);
    serde_json::from_value(value).unwrap()
}
#[test]
#[ignore = "requires trusted QC provider"]
fn loaded_collector_response_exposes_missing_wrong_sign_and_cross_charge_faults() {
    use circuit_simulator::{
        backend_faer::FaerSparseLu, compile::compile, linalg::LinearSolver,
        solver_contract::SparseComplexSystem, sparse::CscMatrix,
    };
    use num_complex::Complex64 as C;
    for polarity in [-1, 1] {
        let r = loaded_request(polarity);
        let plan = compile(&r.circuit).unwrap();
        let bias = circuit_simulator::dc::operating_point(&plan, &FaerSparseLu).unwrap();
        let g = circuit_simulator::newton::conductance_at_bias_csc(&plan, &bias).unwrap();
        let c = circuit_simulator::newton::charge_at_bias_csc(&plan, &bias).unwrap();
        let mut rhs = vec![C::default(); plan.unknown_count()];
        rhs[plan.branch_index("vb").unwrap()] = C::new(0.001, 0.);
        let omega = std::f64::consts::TAU * 1e9;
        let correct_system = SparseComplexSystem::from_real_parts(&g, &c, omega).unwrap();
        let correct = FaerSparseLu
            .solve_complex_csc(&correct_system, &rhs)
            .unwrap();
        assert!(correct[0].norm() > 1e-4);
        for mode in ["missing", "wrong_sign", "diagonal_only"] {
            let mut wrong = circuit_simulator::linalg::Matrix::zeros(plan.unknown_count()).unwrap();
            for (row, col, value) in c.entries() {
                if mode == "wrong_sign" {
                    wrong.values[row * plan.unknown_count() + col] -= value;
                } else if mode == "diagonal_only" && row == col {
                    wrong.values[row * plan.unknown_count() + col] += value;
                }
            }
            let system = SparseComplexSystem::from_real_parts(
                &g,
                &CscMatrix::from_dense(&wrong).unwrap(),
                omega,
            )
            .unwrap();
            let candidate = FaerSparseLu.solve_complex_csc(&system, &rhs).unwrap();
            let difference = (candidate[0] - correct[0]).norm();
            let native_bound = 1e-6 + 1e-4 * correct[0].norm();
            eprintln!(
                "CHARGE_FAULT polarity={polarity} mode={mode} output_difference={difference:e} unchanged_native_bound={native_bound:e}"
            );
            assert!(
                difference > native_bound,
                "charge omission must change a free output beyond the actual comparison floor"
            );
        }
    }
}

#[test]
#[ignore = "requires trusted QC provider"]
fn tied_terminal_full_global_charge_derivative_preserves_additive_scatter() {
    use circuit_simulator::{circuit::Element, ids::NodeId};
    for tied in [false, true] {
        let mut r = loaded_request(1);
        if tied {
            if let Element::Vbic { base, .. } = &mut r.circuit.elements[2] {
                *base = NodeId(1);
            }
            if let Element::Voltage { volts, .. } = &mut r.circuit.elements[0] {
                *volts = 0.65;
            }
        }
        let plan = circuit_simulator::compile::compile(&r.circuit).unwrap();
        let x = circuit_simulator::dc::operating_point(&plan, &circuit_simulator::backend::DenseLu)
            .unwrap();
        let value = serde_json::to_value(&r.circuit.elements[2]).unwrap();
        let m = &value["model"];
        let mut parameters = Vec::new();
        for (key, scope) in [
            ("model_parameters", spice_vbic_host::Scope::Model),
            ("instance_parameters", spice_vbic_host::Scope::Instance),
        ] {
            for (name, number) in m[key].as_object().unwrap() {
                parameters.push(spice_vbic_host::Parameter {
                    scope,
                    name: name.clone(),
                    value: spice_vbic_host::Value::CatalogNumber(number.as_f64().unwrap()),
                });
            }
        }
        let model = spice_vbic_host::Model::new(1, &parameters, 27., 1e-12).unwrap();
        let nodes = if let Element::Vbic {
            p,
            n,
            base,
            substrate,
            internal_nodes,
            ..
        } = &r.circuit.elements[2]
        {
            let mut nodes = vec![*p, *base, *n, *substrate];
            nodes.extend(internal_nodes);
            nodes
        } else {
            unreachable!()
        };
        let charge = |state: &[f64]| {
            let local: Vec<_> = nodes
                .iter()
                .map(|node| if node.0 == 0 { 0. } else { state[node.0 - 1] })
                .collect();
            let trial = model.evaluate_dynamic(&local).unwrap();
            let mut global = vec![0.; state.len()];
            for (node, q) in nodes.iter().zip(trial.charges) {
                if node.0 != 0 {
                    global[node.0 - 1] += q;
                }
            }
            global
        };
        let c = circuit_simulator::newton::charge_at_bias_csc(&plan, &x).unwrap();
        let mut dense = vec![0.; x.len() * x.len()];
        for (row, col, value) in c.entries() {
            dense[row * x.len() + col] += value;
        }
        for col in 0..x.len() {
            let mut plus = x.clone();
            let mut minus = x.clone();
            let h = 2e-6;
            plus[col] += h;
            minus[col] -= h;
            let p = charge(&plus);
            let m = charge(&minus);
            for row in 0..x.len() {
                let fd = (p[row] - m[row]) / (2. * h);
                let expected = dense[row * x.len() + col];
                assert!(
                    (fd - expected).abs() <= 2e-19 + 2e-6 * fd.abs().max(expected.abs()),
                    "tied={tied} row={row} col={col}"
                );
            }
        }
    }
}
#[test]
#[ignore = "requires trusted QC provider"]
fn seeded_complex_forcing_and_frequency_preserve_loaded_linear_response_on_cpu_providers() {
    use num_complex::Complex64 as C;
    use proptest::{
        prelude::*,
        test_runner::{Config, RngSeed, TestRunner},
    };
    let mut runner = TestRunner::new(Config {
        cases: 16,
        rng_seed: RngSeed::Fixed(20261202150),
        failure_persistence: None,
        ..Default::default()
    });
    runner
        .run(
            &(3i32..10, -2f64..2., -2f64..2., proptest::bool::ANY),
            |(exponent, a, b, pnp)| {
                let mut r = loaded_request(if pnp { -1 } else { 1 });
                let f = 10f64.powi(exponent);
                r.analysis = api::Analysis::Ac {
                    frequencies_hz: vec![f],
                    source_phasors: vec![
                        api::AcSourcePhasor {
                            id: "vc".into(),
                            real: 0.,
                            imag: 0.,
                        },
                        api::AcSourcePhasor {
                            id: "vb".into(),
                            real: 0.001,
                            imag: 0.,
                        },
                    ],
                };
                let reference = api::run(&r).unwrap();
                if let api::Analysis::Ac { source_phasors, .. } = &mut r.analysis {
                    source_phasors[1].real *= a;
                    source_phasors[1].imag = 0.001 * b;
                }
                for backend in ["lu", "faer"] {
                    r.backend = backend.into();
                    let actual = api::run(&r).unwrap();
                    prop_assert!(!actual.consistency.has_failures());
                    for (i, (x, y)) in reference.ac_samples[0]
                        .values
                        .iter()
                        .zip(&actual.ac_samples[0].values)
                        .enumerate()
                    {
                        let expected = C::new(x.real, x.imag) * C::new(a, b);
                        let found = C::new(y.real, y.imag);
                        let absolute = if actual.signals[i].unit == "V" {
                            1e-12
                        } else {
                            1e-15
                        };
                        prop_assert!(
                            (found - expected).norm() <= absolute + 1e-9 * expected.norm()
                        );
                    }
                }
                Ok(())
            },
        )
        .unwrap();
}

/// A moving base excitation must integrate every QC coordinate, including the
/// two normalized excess-phase states, instead of holding an AC-only bias.
#[test]
#[ignore = "requires trusted full-node QC provider"]
fn configured_vbic_backward_euler_integrates_charge_and_audits_full_state() {
    configured_vbic_charge_check(circuit_simulator::configured::Method::BackwardEuler);
}
#[test]
#[ignore = "requires trusted full-node QC provider"]
fn configured_vbic_trapezoidal_integrates_charge_and_audits_full_state() {
    configured_vbic_charge_check(circuit_simulator::configured::Method::Trapezoidal);
}
fn configured_vbic_charge_check(method: circuit_simulator::configured::Method) {
    use circuit_simulator::{configured::TransientConfig, sources::SourceOverride, waveform::Waveform};
    let mut r = request();
    r.analysis = api::Analysis::TransientConfigured { options: TransientConfig {
        stop_s: 2e-10, max_step_s: 1e-11, method,
        sources: vec![SourceOverride { id: "vb".into(), waveform: Waveform::Sine {
            offset: 0.65, amplitude: 0.001, frequency_hz: 1e9, phase_rad: 0.,
        }}], ..Default::default()
    }};
    let result = api::run(&r).expect("QC endpoint charge integration must execute");
    assert!(result.samples.len() >= 20);
    assert!(!result.consistency.has_failures());
    let first = &result.samples[0].values;
    let last = &result.samples.last().unwrap().values;
    assert!((last[1] - first[1]).abs() > 1e-4, "base excitation must move");
    if let api::Analysis::TransientConfigured { options } = &r.analysis {
        let previous = &result.samples[result.samples.len()-2];
        let endpoint = result.samples.last().unwrap();
        let audit = circuit_simulator::audit::configured_step(&r.circuit,previous,endpoint,options,Default::default()).unwrap();
        assert!(!audit.has_failures());
        assert!(audit.checks.iter().any(|c| c.id.starts_with("device_state:")), "auxiliary checks must be present");
        let mut broken = endpoint.clone(); broken.values[9] += 0.01;
        assert!(circuit_simulator::audit::configured_step(&r.circuit,previous,&broken,options,Default::default()).unwrap().has_failures(),
            "tampering with normalized storage must fail the independent audit");
    }
    assert!((last[9] - first[9]).abs() > 1e-12 || (last[10] - first[10]).abs() > 1e-12,
        "excess-phase coordinates must evolve");
}

/// Cross derivatives must include storage in electrical AND normalized rows.
/// Central differences challenge the assembled analytic Jacobian at two time
/// scales; the history is immutable and invalid trials cannot poison a retry.
#[test]
#[ignore = "requires trusted full-node QC provider"]
fn vbic_transient_jacobian_and_failed_trial_recovery() {
    use circuit_simulator::{compile::compile, newton::{linearize_backward_euler, linearize}};
    let r = request();
    let dc = api::run(&r).unwrap();
    let old = dc.samples[0].values.clone();
    let plan = compile(&r.circuit).unwrap();
    let mut trial = old.clone();
    trial[1] += 0.0003;
    trial[9] += 1e-6;
    for h in [1e-11, 1e-9] {
        let exact = linearize_backward_euler(&plan,&trial,&old,h,plan.rhs()).unwrap();
        for column in 0..trial.len() {
            let delta = 1e-7 * trial[column].abs().max(1e-3);
            let mut plus = trial.clone(); plus[column] += delta;
            let mut minus = trial.clone(); minus[column] -= delta;
            let a = linearize_backward_euler(&plan,&plus,&old,h,plan.rhs()).unwrap();
            let b = linearize_backward_euler(&plan,&minus,&old,h,plan.rhs()).unwrap();
            for row in 0..trial.len() {
                let fd = (a.residual[row]-b.residual[row])/(2.*delta);
                let analytic = exact.jacobian.values[row * exact.jacobian.n + column];
                assert!((fd-analytic).abs() <= 1e-6 + 2e-4*analytic.abs(),
                    "row {row}, col {column}, h {h}: finite difference {fd}, analytic {analytic}");
            }
        }
        assert!(linearize_backward_euler(&plan,&trial,&old,0.,plan.rhs()).is_err());
        let retried = linearize_backward_euler(&plan,&trial,&old,h,plan.rhs()).unwrap();
        assert_eq!(exact.residual,retried.residual);
        assert!(exact.residual.iter().zip(linearize(&plan,&trial).unwrap().residual)
            .any(|(dynamic,static_f)|(dynamic-static_f).abs()>1e-8), "storage must contribute");
    }
    assert_eq!(old,dc.samples[0].values,"accepted history must stay unchanged");
}
#[test]
#[ignore = "requires trusted full-node QC provider"]
fn loaded_polarities_adaptive_retry_preserves_endpoint_history() {
    use circuit_simulator::{adaptive::AdaptiveOptions, configured::{Method,TransientConfig}, sources::SourceOverride, waveform::Waveform};
    for polarity in [-1,1] {
        for method in [Method::BackwardEuler,Method::Trapezoidal] {
            let mut r = loaded_request(polarity);
            r.analysis = api::Analysis::TransientConfigured { options: TransientConfig {
                stop_s: 2e-10, max_step_s: 1e-10, method,
                sources: vec![SourceOverride { id:"vb".into(), waveform:Waveform::Sine {
                    offset:0.65*f64::from(polarity), amplitude:0.001*f64::from(polarity),
                    frequency_hz:1e9, phase_rad:0.,
                }}],
                adaptive:Some(AdaptiveOptions { relative:1e-4,current_relative:None,
                    voltage_absolute:1e-7,current_absolute:1e-10,min_step_s:1e-14,max_attempts:10000 }),
                ..Default::default()
            }};
            let endpoints = api::run(&r).unwrap();
            assert!(!endpoints.consistency.has_failures());
            assert!(endpoints.samples.len()>3,"adaptive work must resolve the excitation");
            if let api::Analysis::TransientConfigured{options}=&mut r.analysis {
                options.retain_adaptive_midpoints=true;
            }
            let retained = api::run(&r).unwrap();
            assert!(!retained.consistency.has_failures());
            for sample in &endpoints.samples {
                let same = retained.samples.iter().find(|s|s.time_s==sample.time_s).unwrap();
                assert_eq!(sample.values,same.values,"publication must not change accepted history");
            }
            assert!(retained.samples.len()>endpoints.samples.len());
        }
    }
}