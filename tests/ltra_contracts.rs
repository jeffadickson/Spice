//! Exact distributed RL(C) port laws, independent of any lumped ladder.
use circuit_simulator::{
    ac::ac,
    backend::DenseLu,
    circuit::{Circuit, Element},
    compile::compile,
    dc::operating_point,
    ids::NodeId,
    ltra::Model,
    transient::{TransientOptions, transient},
};
#[test]
fn dc_keeps_two_independent_common_modes() {
    let model = Model {
        resistance: 2.,
        inductance: 0.,
        capacitance: 1e-6,
        length: 3.,
    };
    let circuit = Circuit {
        nodes: ["0", "a", "b", "c", "d"].map(str::to_owned).into(),
        elements: vec![
            Element::Voltage {
                id: "v1".into(),
                p: NodeId(1),
                n: NodeId(0),
                volts: 7.,
            },
            Element::Voltage {
                id: "v2".into(),
                p: NodeId(2),
                n: NodeId(0),
                volts: 2.,
            },
            Element::Voltage {
                id: "v3".into(),
                p: NodeId(4),
                n: NodeId(0),
                volts: 11.,
            },
            Element::Resistor {
                id: "r".into(),
                p: NodeId(3),
                n: NodeId(4),
                ohms: 6.,
            },
            Element::Ltra {
                id: "o1".into(),
                p: NodeId(1),
                n: NodeId(2),
                p2: NodeId(3),
                n2: NodeId(4),
                model,
                history_controls: None,
            },
        ],
    };
    let plan = compile(&circuit).unwrap();
    let x = operating_point(&plan, &DenseLu).unwrap();
    assert!((x[2] - 13.5).abs() < 1e-12);
    assert!((x[1] - 2.).abs() < 1e-12);
    assert!((x[3] - 11.).abs() < 1e-12);
    let result = ac(&plan, &[0., 1000.], &DenseLu).unwrap();
    assert!((result[0].values[2].real - 13.5).abs() < 1e-12);
    for method in [
        circuit_simulator::configured::Method::BackwardEuler,
        circuit_simulator::configured::Method::Trapezoidal,
    ] {
        assert_eq!(
            circuit_simulator::linear_dynamic::assemble(
                &plan,
                method,
                &x,
                1e-4,
                plan.rhs(),
                plan.rhs()
            )
            .err()
            .unwrap()
            .code,
            circuit_simulator::error::ErrorCode::Unsupported
        );
    }
    let error = transient(
        &plan,
        &DenseLu,
        &TransientOptions {
            stop_s: 1e-3,
            step_s: 1e-4,
            max_steps: 20,
        },
    )
    .unwrap_err();
    assert_eq!(error.code, circuit_simulator::error::ErrorCode::Unsupported);
}
#[test]
fn distributed_rc_open_port_is_sech_transfer() {
    let m = Model {
        resistance: 100.,
        inductance: 0.,
        capacitance: 1e-6,
        length: 2.,
    };
    for omega in [1e-12, 1., 1e3, 1e8] {
        let y = m.admittance(omega).unwrap();
        let z =
            num_complex::Complex64::new(0., omega * m.resistance * m.capacitance).sqrt() * m.length;
        let transfer = -y[1] / y[0];
        let expected = num_complex::Complex64::new(1., 0.) / z.cosh();
        assert!((transfer - expected).norm() < 1e-12);
        assert!(y[0].re >= 0.);
        assert!(y[0].re + y[1].re >= -1e-12);
        assert!(y[0].re - y[1].re >= 0.);
    }
}
#[test]
fn invalid_models_and_frequency_refuse() {
    let m = Model {
        resistance: 1.,
        inductance: 0.,
        capacitance: 1.,
        length: 1.,
    };
    for invalid in [
        Model {
            resistance: 0.,
            ..m
        },
        Model {
            inductance: -1.,
            ..m
        },
        Model {
            capacitance: 0.,
            ..m
        },
        Model {
            length: f64::INFINITY,
            ..m
        },
    ] {
        assert!(invalid.validate().is_err());
    }
    for w in [-1., f64::NAN, f64::INFINITY] {
        assert!(m.admittance(w).is_err());
    }
}
#[test]
fn authored_rlc_matches_pinned_ngspice_reference() {
    let model = Model {
        resistance: 12.45,
        inductance: 8.972e-9,
        capacitance: 0.468e-12,
        length: 16.,
    };
    let circuit = Circuit {
        nodes: ["0", "source", "input", "output"].map(str::to_owned).into(),
        elements: vec![
            Element::Voltage {
                id: "vdrive".into(),
                p: NodeId(1),
                n: NodeId(0),
                volts: 1.,
            },
            Element::Resistor {
                id: "source".into(),
                p: NodeId(1),
                n: NodeId(2),
                ohms: 50.,
            },
            Element::Ltra {
                id: "oline".into(),
                p: NodeId(2),
                n: NodeId(0),
                p2: NodeId(3),
                n2: NodeId(0),
                model,
                history_controls: None,
            },
            Element::Resistor {
                id: "load".into(),
                p: NodeId(3),
                n: NodeId(0),
                ohms: 50.,
            },
        ],
    };
    let plan = compile(&circuit).unwrap();
    let expected = [
        (1e6, 0.1671094, -0.00100498),
        (1e7, 0.1668228, -0.0100443),
        (1e8, 0.1391441, -0.0951989),
        (1e9, 0.1916019, -0.0501469),
    ];
    #[cfg_attr(not(feature = "intel-opencl"), allow(unused_mut))]
    let mut solvers: Vec<Box<dyn circuit_simulator::linalg::LinearSolver>> = vec![
        Box::new(DenseLu),
        Box::new(circuit_simulator::backend_faer::FaerSparseLu),
    ];
    #[cfg(feature = "intel-opencl")]
    {
        solvers.push(Box::new(circuit_simulator::backend_intel::IntelOpenCl));
    }
    for solver in &solvers {
        for (f, re, im) in expected {
            let sample = ac(&plan, &[f], solver.as_ref()).unwrap().remove(0);
            let actual = num_complex::Complex64::new(sample.values[2].real, sample.values[2].imag);
            // Retained independent stdout has seven decimal digits: this bound reflects
            // reference rounding only. Full coordinator comparison is a separate gate.
            assert!(
                (actual - num_complex::Complex64::new(re, im)).norm() < 8e-8,
                "{} {f} {actual}",
                solver.name()
            );
            assert!(
                !circuit_simulator::audit::ac(&circuit, &sample, &[], Default::default())
                    .unwrap()
                    .has_failures()
            );
        }
    }
    #[cfg(feature = "intel-opencl")]
    spice_intel_host::shutdown().unwrap();
}

#[test]
fn ac_is_reciprocal_passive_and_length_cascades() {
    use proptest::prelude::*;
    let mut runner = proptest::test_runner::TestRunner::new_with_rng(
        proptest::test_runner::Config {
            cases: 96,
            ..Default::default()
        },
        proptest::test_runner::TestRng::from_seed(
            proptest::test_runner::RngAlgorithm::ChaCha,
            &[42u8; 32],
        ),
    );
    runner
        .run(
            &(
                0.1f64..100.,
                0.0f64..1e-3,
                1e-10f64..1e-5,
                0.1f64..10.,
                1f64..1e5,
            ),
            |(r, l, c, len, w)| {
                let m = Model {
                    resistance: r,
                    inductance: l,
                    capacitance: c,
                    length: len,
                };
                let y = m.admittance(w).unwrap();
                prop_assert!(y[0].re + y[1].re >= -1e-12);
                prop_assert!(y[0].re - y[1].re >= -1e-12);
                let twice = Model {
                    length: len * 2.,
                    ..m
                }
                .admittance(w)
                .unwrap();
                // Eliminate the middle differential port of two identical sections.
                let diag = y[0] - y[1] * y[1] / (2. * y[0]);
                let cross = -y[1] * y[1] / (2. * y[0]);
                prop_assert!((diag - twice[0]).norm() < 1e-10 * (1. + diag.norm()));
                prop_assert!((cross - twice[1]).norm() < 1e-10 * (1. + cross.norm()));
                Ok(())
            },
        )
        .unwrap();
}
#[test]
fn mixed_nonlinear_bias_preserves_line_ac_admission() {
    let model = Model {
        resistance: 100.,
        inductance: 0.,
        capacitance: 1e-6,
        length: 1.,
    };
    let circuit = Circuit {
        nodes: ["0", "input", "output"].map(str::to_owned).into(),
        elements: vec![
            Element::Voltage {
                id: "v".into(),
                p: NodeId(1),
                n: NodeId(0),
                volts: 0.,
            },
            Element::Ltra {
                id: "o".into(),
                p: NodeId(1),
                n: NodeId(0),
                p2: NodeId(2),
                n2: NodeId(0),
                model,
                history_controls: None,
            },
            Element::Diode {
                id: "d".into(),
                p: NodeId(2),
                n: NodeId(0),
                saturation_amps: 1e-12,
                thermal_volts: 0.025,
            },
        ],
    };
    let plan = compile(&circuit).unwrap();
    let f = 1234.;
    let source = circuit_simulator::api::AcSourcePhasor {
        id: "v".into(),
        real: 1.,
        imag: 0.,
    };
    let sample = circuit_simulator::ac::ac_with_source_phasors(&plan, &[f], &[source], &DenseLu)
        .unwrap()
        .remove(0);
    let z = num_complex::Complex64::new(
        0.,
        std::f64::consts::TAU * f * model.resistance * model.capacitance,
    )
    .sqrt()
        * model.length;
    // ABCD line equations terminated by the independently known zero-bias diode slope.
    let expected = 1.
        / (z.cosh()
            + num_complex::Complex64::new(model.resistance, 0.) * model.length / z
                * z.sinh()
                * (1e-12 / 0.025));
    let actual = num_complex::Complex64::new(sample.values[1].real, sample.values[1].imag);
    assert!((actual - expected).norm() < 1e-12);
}
#[test]
fn ac_line_replacement_preserves_load_below_dc_roundoff() {
    let model = Model {
        resistance: 1e-20,
        inductance: 1.,
        capacitance: 1.,
        length: 1.,
    };
    let circuit = Circuit {
        nodes: ["0", "input", "output"].map(str::to_owned).into(),
        elements: vec![
            Element::Voltage {
                id: "v".into(),
                p: NodeId(1),
                n: NodeId(0),
                volts: 1.,
            },
            Element::Ltra {
                id: "o".into(),
                p: NodeId(1),
                n: NodeId(0),
                p2: NodeId(2),
                n2: NodeId(0),
                model,
                history_controls: None,
            },
            Element::Resistor {
                id: "load".into(),
                p: NodeId(2),
                n: NodeId(0),
                ohms: 1.,
            },
        ],
    };
    let plan = compile(&circuit).unwrap();
    let sample = ac(&plan, &[0.1], &DenseLu).unwrap().remove(0);
    let actual = num_complex::Complex64::new(sample.values[1].real, sample.values[1].imag);
    let expected = num_complex::Complex64::from_polar(1., -std::f64::consts::TAU * 0.1);
    assert!(
        (actual - expected).norm() < 1e-12,
        "matched lossless limit must retain finite load: {actual}"
    );
    assert!(
        circuit_simulator::linear_dynamic::assemble(
            &plan,
            circuit_simulator::configured::Method::BackwardEuler,
            &[0.; 3],
            1e-3,
            &[0.; 3],
            &[0.; 3]
        )
        .is_err()
    );
}
#[test]
fn finite_large_voltage_line_power_avoids_square_overflow() {
    let model = Model {
        resistance: 1e200,
        inductance: 0.,
        capacitance: 1e-12,
        length: 1.,
    };
    let circuit = Circuit {
        nodes: ["0", "input", "output"].map(str::to_owned).into(),
        elements: vec![
            Element::Voltage {
                id: "v1".into(),
                p: NodeId(1),
                n: NodeId(0),
                volts: 5e199,
            },
            Element::Voltage {
                id: "v2".into(),
                p: NodeId(2),
                n: NodeId(0),
                volts: 0.,
            },
            Element::Ltra {
                id: "o".into(),
                p: NodeId(1),
                n: NodeId(0),
                p2: NodeId(2),
                n2: NodeId(0),
                model,
                history_controls: None,
            },
        ],
    };
    let plan = compile(&circuit).unwrap();
    let state = [5e199, 0., -0.5, 0.5];
    let power = circuit_simulator::power::dc_power(&plan, &state).unwrap();
    assert!(power.sum_absorbed_w.is_finite());
    assert_eq!(power.devices[2].absorbed_w, 2.5e199);
    assert!(
        !circuit_simulator::audit::dc(&circuit, &state, Default::default(), None)
            .unwrap()
            .has_failures()
    );
}
