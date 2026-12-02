//! Linear storage audits distinguish endpoint representation from verified KCL.
use circuit_simulator::{
    audit::{self, CheckStatus},
    circuit::{Circuit, Element},
    ids::NodeId,
};
fn circuit() -> Circuit {
    Circuit {
        nodes: vec!["0".into(), "input".into(), "cap".into()],
        elements: vec![
            Element::Voltage {
                id: "v".into(),
                p: NodeId(1),
                n: NodeId(0),
                volts: 2.000976467138777,
            },
            Element::Resistor {
                id: "r".into(),
                p: NodeId(1),
                n: NodeId(2),
                ohms: 1.,
            },
            Element::Capacitor {
                id: "c".into(),
                p: NodeId(2),
                n: NodeId(0),
                farads: 1.,
            },
        ],
    }
}
#[test]
fn biased_endpoint_quantization_remains_unavailable_not_a_false_kcl_failure() {
    let c = circuit();
    let before = [2., 2., 0.];
    let after = [
        2.000976467138777,
        2.0000000001907163,
        -0.0009764669480607502,
    ];
    let report = audit::backward_euler_step(
        &c,
        &before,
        &after,
        1.953124999999785e-7,
        Default::default(),
    )
    .unwrap();
    for id in ["kcl:0", "kcl:cap"] {
        let check = report.checks.iter().find(|c| c.id == id).unwrap();
        assert_eq!(check.status, CheckStatus::NotChecked, "{check:?}");
        assert!(check.discrepancy.unwrap().abs() > check.tolerance.unwrap());
        assert!(check.reason.as_ref().unwrap().contains("representation"));
    }
    assert_eq!(
        report
            .checks
            .iter()
            .find(|c| c.id == "kcl:input")
            .unwrap()
            .status,
        CheckStatus::Passed
    );
    assert!(!report.has_failures());
}
#[test]
fn true_current_error_above_representation_envelope_is_still_failed() {
    let c = circuit();
    let before = [2., 2., 0.];
    let after = [
        2.000976467138777,
        2.0000000001907163,
        -0.0009769669480607502,
    ];
    let report = audit::backward_euler_step(
        &c,
        &before,
        &after,
        1.953124999999785e-7,
        Default::default(),
    )
    .unwrap();
    assert!(report.has_failures());
    assert_eq!(
        report
            .checks
            .iter()
            .find(|c| c.id == "kcl:0")
            .unwrap()
            .status,
        CheckStatus::Failed
    );
}
#[test]
fn summary_retains_unavailability_even_if_a_later_sample_passes() {
    use audit::{AuditReport, Check};
    let mut report = AuditReport {
        checks: vec![Check::not_checked(
            "kcl:cap",
            "A",
            "representation limit at accepted time_s=1",
        )],
    };
    report.merge_worst(AuditReport {
        checks: vec![Check::measured("kcl:cap", 0., 1e-10, "A")],
    });
    assert_eq!(report.checks[0].status, CheckStatus::NotChecked);
    report.merge_worst(AuditReport {
        checks: vec![Check::measured("kcl:cap", 2e-10, 1e-10, "A")],
    });
    assert_eq!(report.checks[0].status, CheckStatus::Failed);
    let mut unavailable = Check::measured("kcl:cap", 1e-6, 1e-10, "A");
    unavailable.status = CheckStatus::NotChecked;
    unavailable.reason = Some("representation uncertainty".into());
    report.merge_worst(AuditReport {
        checks: vec![unavailable],
    });
    assert_eq!(report.checks[0].status, CheckStatus::Failed);
}

fn two_interval_request() -> circuit_simulator::api::Request {
    serde_json::from_value(serde_json::json!({"schema_version":"1","case_id":"capacitive-precision-history","backend":"faer","circuit":{"nodes":["0","input","cap"],"elements":[{"kind":"voltage","id":"v","p":1,"n":0,"volts":2.0},{"kind":"resistor","id":"r","p":1,"n":2,"ohms":1.0},{"kind":"capacitor","id":"c","p":2,"n":0,"farads":1.0}]},"analysis":{"kind":"transient_configured","options":{"stop_s":0.0010001953125,"max_step_s":0.001,"max_steps":16,"accepted_times_s":[0.0,1.953124999999785e-7,0.0010001953125],"method":"backward_euler","sources":[{"id":"v","waveform":{"kind":"pwl","points":[{"time_s":0.0,"value":2.0},{"time_s":1.953124999999785e-7,"value":2.000976467138777}]}}]}}})).unwrap()
}
#[test]
fn public_manifest_retains_early_precision_limit_after_later_verified_interval() {
    use circuit_simulator::api;
    let request = two_interval_request();
    let result = api::run(&request).unwrap();
    let api::Analysis::TransientConfigured { mut options } = request.analysis.clone() else {
        panic!()
    };
    options.adaptive = None;
    let samples = &result.samples;
    let last = audit::configured_step(
        &request.circuit,
        &samples[samples.len() - 2],
        &samples[samples.len() - 1],
        &options,
        Default::default(),
    )
    .unwrap();
    assert_eq!(
        last.checks
            .iter()
            .find(|c| c.id == "kcl:cap")
            .unwrap()
            .status,
        CheckStatus::Passed
    );
    let merged = result
        .consistency
        .checks
        .iter()
        .find(|c| c.id == "kcl:cap")
        .unwrap();
    assert_eq!(merged.status, CheckStatus::NotChecked);
    assert!(merged.reason.as_ref().unwrap().contains("accepted time_s="));
    assert!(
        result
            .diagnostics
            .iter()
            .any(|d| d.code == "physical_audit_representation_limited")
    );
    let json = serde_json::to_value(result).unwrap();
    let check = json["consistency"]["checks"]
        .as_array()
        .unwrap()
        .iter()
        .find(|v| v["id"] == "kcl:cap")
        .unwrap();
    assert_eq!(check["status"], "not_checked");
    assert!(check["discrepancy"].is_number() && check["tolerance"].is_number());
}
#[test]
fn invalid_intervals_and_unrepresentable_uncertainty_are_explicit() {
    use circuit_simulator::error::ErrorCode;
    let c = circuit();
    let before = [2., 2., 0.];
    let after = [
        2.000976467138777,
        2.0000000001907163,
        -0.0009764669480607502,
    ];
    for h in [0., -1., f64::NAN, f64::INFINITY] {
        assert_eq!(
            audit::backward_euler_step(&c, &before, &after, h, Default::default())
                .unwrap_err()
                .code,
            ErrorCode::InvalidInput
        );
    }
    let mut large = circuit();
    if let Element::Capacitor { farads, .. } = &mut large.elements[2] {
        *farads = f64::MAX;
    }
    if let Element::Voltage { volts, .. } = &mut large.elements[0] {
        *volts = 1.;
    }
    assert_eq!(
        audit::backward_euler_step(
            &large,
            &[1., 1., 0.],
            &[1., 1., 0.],
            0_f64.next_up(),
            Default::default()
        )
        .unwrap_err()
        .code,
        ErrorCode::Unsupported
    );
}
#[test]
fn seeded_dyadic_rc_pairs_preserve_physics_and_detect_faults() {
    use proptest::{
        prelude::*,
        test_runner::{Config, RngSeed, TestRunner},
    };
    let mut runner = TestRunner::new(Config {
        cases: 96,
        rng_seed: RngSeed::Fixed(202612020981),
        failure_persistence: None,
        ..Default::default()
    });
    runner
        .run(
            &(-10i32..30, -30i32..-10, -10i32..10, any::<bool>()),
            |(bias_exponent, h_exponent, c_exponent, negative)| {
                let bias = 2_f64.powi(bias_exponent) * if negative { -1. } else { 1. };
                let h = 2_f64.powi(h_exponent);
                let cap = 2_f64.powi(c_exponent);
                let vc = bias.next_up();
                let current = cap * (vc - bias) / h;
                let vin = vc + current;
                let mut c = circuit();
                if let Element::Capacitor { farads, .. } = &mut c.elements[2] {
                    *farads = cap;
                }
                if let Element::Voltage { volts, .. } = &mut c.elements[0] {
                    *volts = vin;
                }
                let before = [bias, bias, 0.];
                let after = [vin, vc, -current];
                let report =
                    audit::backward_euler_step(&c, &before, &after, h, Default::default()).unwrap();
                prop_assert!(!report.has_failures(), "{report:?}");
                let mut corrupt = after;
                corrupt[2] -= 1000. * current.abs() + 1e-4;
                let report =
                    audit::backward_euler_step(&c, &before, &corrupt, h, Default::default())
                        .unwrap();
                prop_assert_eq!(
                    report
                        .checks
                        .iter()
                        .find(|c| c.id == "kcl:0")
                        .unwrap()
                        .status,
                    CheckStatus::Failed
                );
                Ok(())
            },
        )
        .unwrap();
}

#[test]
fn zero_offset_rc_is_verified_not_blanket_unavailable() {
    let h = 1.953124999999785e-7;
    let vin = 0.000976467138777;
    let current = vin / (1. + h);
    let after = [vin, h * current, -current];
    let mut c = circuit();
    if let Element::Voltage { volts, .. } = &mut c.elements[0] {
        *volts = vin;
    }
    let report = audit::backward_euler_step(&c, &[0.; 3], &after, h, Default::default()).unwrap();
    assert!(
        report
            .checks
            .iter()
            .all(|c| c.status == CheckStatus::Passed),
        "{report:?}"
    );
}

#[test]
fn negative_start_and_reversed_absolute_intervals_are_refused() {
    use circuit_simulator::{api, error::ErrorCode, transient::Sample};
    let request = two_interval_request();
    let api::Analysis::TransientConfigured { options } = request.analysis else {
        panic!()
    };
    for (a, b) in [
        (-1e-7, 0.),
        (0., 0.),
        (1e-7, 0.),
        (f64::NAN, 1e-7),
        (0., f64::INFINITY),
    ] {
        let before = Sample {
            time_s: a,
            values: vec![2., 2., 0.],
        };
        let after = Sample {
            time_s: b,
            values: vec![2., 2., 0.],
        };
        let error = audit::configured_step(
            &request.circuit,
            &before,
            &after,
            &options,
            Default::default(),
        )
        .unwrap_err();
        assert_eq!(error.code, ErrorCode::InvalidInput);
        assert_eq!(error.message, "invalid configured audit interval");
    }
}
#[cfg(feature = "intel-opencl")]
#[test]
#[ignore = "requires explicit trusted real Intel OpenCL provider"]
fn actual_intel_rc_retains_the_same_unavailable_precision_history() {
    use circuit_simulator::api;
    let mut request = two_interval_request();
    let cpu = api::run(&request).unwrap();
    request.backend = "intel".into();
    let gpu = api::run(&request).unwrap();
    assert!(!gpu.consistency.has_failures());
    assert!(
        gpu.diagnostics
            .iter()
            .any(|d| d.code == "physical_audit_representation_limited")
    );
    assert_eq!(
        gpu.consistency
            .checks
            .iter()
            .find(|c| c.id == "kcl:cap")
            .unwrap()
            .status,
        CheckStatus::NotChecked
    );
    for (a, b) in cpu.samples.iter().zip(&gpu.samples) {
        assert_eq!(a.time_s, b.time_s);
        for (a, b) in a.values.iter().zip(&b.values) {
            assert!((a - b).abs() <= 1e-10 + 1e-8 * a.abs(), "{a} versus {b}");
        }
    }
    spice_intel_host::shutdown().unwrap();
}

#[test]
fn trapezoidal_biased_zero_offset_and_corrupt_currents_have_distinct_outcomes() {
    use circuit_simulator::{
        configured::{Method, TransientConfig},
        sources::SourceOverride,
        transient::Sample,
        waveform::{Point, Waveform},
    };
    let h = 1.953124999999785e-7;
    for (bias, corrupt, expected) in [
        (2., false, CheckStatus::NotChecked),
        (0., false, CheckStatus::Passed),
        (2., true, CheckStatus::Failed),
    ] {
        let vin = bias + 0.000976467138777;
        let current = (vin - bias) / (1. + h / 2.);
        let vc = bias + h * current / 2.;
        let mut c = circuit();
        if let Element::Voltage { volts, .. } = &mut c.elements[0] {
            *volts = bias;
        }
        let config = TransientConfig {
            stop_s: h,
            max_step_s: h,
            max_steps: 2,
            method: Method::Trapezoidal,
            sources: vec![SourceOverride {
                id: "v".into(),
                waveform: Waveform::Pwl {
                    points: vec![
                        Point {
                            time_s: 0.,
                            value: bias,
                        },
                        Point {
                            time_s: h,
                            value: vin,
                        },
                    ],
                },
            }],
            ..Default::default()
        };
        let before = Sample {
            time_s: 0.,
            values: vec![bias, bias, 0.],
        };
        let after = Sample {
            time_s: h,
            values: vec![vin, vc, -current - if corrupt { 2e-6 } else { 0. }],
        };
        let report =
            audit::configured_step(&c, &before, &after, &config, Default::default()).unwrap();
        assert_eq!(
            report
                .checks
                .iter()
                .find(|c| c.id == "kcl:0")
                .unwrap()
                .status,
            expected,
            "bias{bias} corrupt{corrupt}: {report:?}"
        );
        if !corrupt {
            assert!(!report.has_failures());
        }
    }
}
