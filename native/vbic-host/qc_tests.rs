use super::*;
#[cfg(test)]
mod qc_metadata_contracts {
    use super::*;
    #[test]
    fn public_normalized_layout_and_reference_are_exact_not_inferred() {
        assert_eq!(std::mem::size_of::<QcInfo>(), 32);
        assert_eq!(std::mem::offset_of!(QcInfo, reference_current_amperes), 24);
        let good = QcInfo {
            struct_bytes: 32,
            coordinate_count: 13,
            capability_bits: 1,
            coordinate_convention: 1,
            row_convention: 1,
            policy_flags: 3,
            reference_current_amperes: 1.,
        };
        assert!(validate_qc_info(good, 13).is_ok());
        for bad in [
            QcInfo {
                struct_bytes: 31,
                ..good
            },
            QcInfo {
                coordinate_count: 12,
                ..good
            },
            QcInfo {
                capability_bits: 0,
                ..good
            },
            QcInfo {
                coordinate_convention: 0,
                ..good
            },
            QcInfo {
                row_convention: 0,
                ..good
            },
            QcInfo {
                policy_flags: 0,
                ..good
            },
            QcInfo {
                policy_flags: 1,
                ..good
            },
            QcInfo {
                policy_flags: 2,
                ..good
            },
            QcInfo {
                policy_flags: u32::MAX,
                ..good
            },
            QcInfo {
                reference_current_amperes: 0.,
                ..good
            },
            QcInfo {
                reference_current_amperes: f64::NAN,
                ..good
            },
            QcInfo {
                reference_current_amperes: 2.,
                ..good
            },
        ] {
            assert!(validate_qc_info(bad, 13).is_err());
        }
    }
}

#[cfg(test)]
mod qc_export_contracts {
    // The native facade forms F=-rhs+sum(G*x). A tiny residual can therefore
    // lose absolute bits from O(1) stamp terms. Condition only this finite FD
    // comparison on returned coefficients; this is not a whole-model/libm proof.
    fn formation_uncertainty(trial: &DynamicTrial, x: &[f64], row: usize) -> f64 {
        let n = x.len();
        let magnitude = trial.jacobian[row * n..(row + 1) * n]
            .iter()
            .zip(x)
            .map(|(g, x)| (g * x).abs())
            .sum::<f64>();
        let operations = (2 * n + 2) as f64;
        let unit = f64::EPSILON / 2.;
        let gamma = operations * unit / (1. - operations * unit);
        gamma * (trial.currents[row].abs() + 2. * magnitude)
    }
    use super::*;
    #[test]
    #[ignore = "requires explicitly selected trusted QC DLL and existing diagnostic root"]
    fn full_exported_derivatives_roles_and_private_trial_ownership() {
        for polarity in [-1, 1] {
            for td in [0., 2e-11] {
                for multiplicity in [1., 2.] {
                    let entries = [
                        ("rcx", 1.),
                        ("rci", 2.),
                        ("rbx", 3.),
                        ("rbi", 4.),
                        ("re", 1.),
                        ("rs", 2.),
                        ("rbp", 5.),
                        ("cje", 1e-12),
                        ("cjc", 2e-12),
                        ("cjep", 3e-12),
                        ("cjcp", 4e-12),
                        ("cbeo", 5e-13),
                        ("cbco", 7e-13),
                        ("tf", 1e-11),
                        ("tr", 1e-10),
                        ("qco", 1e-12),
                        ("gamm", 2e-11),
                        ("isp", 1e-16),
                        ("td", td),
                        ("rth", 300.),
                        ("vef", 100.),
                        ("ver", 50.),
                        ("qtf", 0.2),
                        ("wsp", 0.4),
                    ];
                    let mut parameters: Vec<_> = entries
                        .into_iter()
                        .map(|(name, value)| Parameter {
                            scope: Scope::Model,
                            name: name.into(),
                            value: Value::Real(value),
                        })
                        .collect();
                    parameters.push(Parameter {
                        scope: Scope::Instance,
                        name: "m".into(),
                        value: Value::Real(multiplicity),
                    });
                    let model = Model::new(polarity, &parameters, 27., 0.).unwrap();
                    let n = model.nodes().len();
                    let capability = model.dynamic_capability().unwrap().unwrap();
                    assert_eq!(capability.coordinate_count, n);
                    assert_eq!(capability.reference_current_amperes, 1.);
                    let x: Vec<_> = model
                        .nodes()
                        .iter()
                        .map(|name| match name.as_str() {
                            "c" | "collector" | "collCI" => 1.1 * f64::from(polarity),
                            "b" | "base" | "baseBI" => 0.72 * f64::from(polarity),
                            "baseBP" => 0.1 * f64::from(polarity),
                            "s" | "substrate" => -0.2 * f64::from(polarity),
                            "xf1" | "xf2" => 3e-5,
                            _ => 0.,
                        })
                        .collect();
                    let dc = model.evaluate(&x).unwrap();
                    let before = model.evaluate_dynamic(&x).unwrap();
                    assert_eq!(before.currents, dc.currents);
                    assert_eq!(before.jacobian, dc.jacobian);
                    let mut caught_g = 0;
                    let mut caught_c = 0;
                    for col in 0..n {
                        let mut plus = x.clone();
                        let mut minus = x.clone();
                        let h = 2e-6;
                        plus[col] += h;
                        minus[col] -= h;
                        let p = model.evaluate_dynamic(&plus).unwrap();
                        let m = model.evaluate_dynamic(&minus).unwrap();
                        for row in 0..n {
                            let dq = (p.charges[row] - m.charges[row]) / (2. * h);
                            let expected = before.capacitance[row * n + col];
                            let c_bound = 2e-19 + 2e-6 * dq.abs().max(expected.abs());
                            if row != col && dq.abs() > c_bound {
                                caught_c += 1;
                                assert!((dq - 0.).abs() > c_bound);
                                assert!((dq + expected).abs() > c_bound);
                            }
                            assert!(
                                (dq - expected).abs()
                                    <= 2e-19 + 2e-6 * dq.abs().max(expected.abs()),
                                "Q/C pol={polarity} td={td} M={multiplicity} row={row} col={col}"
                            );
                            let df = (p.currents[row] - m.currents[row]) / (2. * h);
                            let expected = before.jacobian[row * n + col];
                            let fd_noise = (formation_uncertainty(&p, &plus, row)
                                + formation_uncertainty(&m, &minus, row))
                                / (2. * h);
                            let bound = 2e-12 + 1e-5 * df.abs().max(expected.abs()) + fd_noise;
                            if row != col && df.abs() > bound {
                                caught_g += 1;
                                assert!((df - 0.).abs() > bound);
                                assert!((df + expected).abs() > bound);
                            }
                            assert!(
                                (df - expected).abs() <= bound,
                                "F/G polarity={polarity} td={td} M={multiplicity} row={row} col={col} plusF={} minusF={} df={df:e} expected={expected:e} error={:e} bound={:e}",
                                p.currents[row],
                                m.currents[row],
                                (df - expected).abs(),
                                2e-12 + 1e-5 * df.abs().max(expected.abs())
                            );
                        }
                    }
                    assert!(
                        caught_g > 0 && caught_c > 0,
                        "offdiagonal zero/sign faults must be observable"
                    );
                    for (row, role) in model.roles().iter().enumerate() {
                        if *role == CoordinateRole::ExcessPhaseState {
                            let expected = if model.nodes()[row] == "xf1" {
                                td
                            } else {
                                td / 3.
                            };
                            assert_eq!(before.capacitance[row * n + row], expected);
                            assert_eq!(before.charges[row], expected * x[row]);
                        }
                    }
                    assert!(matches!(
                        model.evaluate_dynamic(&x[..n - 1]),
                        Err(Error::InvalidInput(_))
                    ));
                    let mut malformed = x.clone();
                    malformed[0] = f64::NAN;
                    assert!(matches!(
                        model.evaluate_dynamic(&malformed),
                        Err(Error::InvalidInput(_))
                    ));
                    let mut overflow = x.clone();
                    for (i, name) in model.nodes().iter().enumerate() {
                        if name.contains("base") || name == "b" {
                            overflow[i] = f64::from(polarity) * 100.;
                        }
                    }
                    assert!(
                        matches!(model.evaluate_dynamic(&overflow), Err(Error::Native { .. })),
                        "finite native failure must not publish or retry"
                    );
                    let after = model.evaluate_dynamic(&x).unwrap();
                    assert_eq!(before.currents, after.currents);
                    assert_eq!(before.jacobian, after.jacobian);
                    assert_eq!(before.charges, after.charges);
                    assert_eq!(before.capacitance, after.capacitance);
                    let clone = model.clone();
                    let other = std::thread::spawn(move || clone.evaluate_dynamic(&x).unwrap())
                        .join()
                        .unwrap();
                    assert_eq!(before.charges, other.charges);
                    assert_eq!(before.capacitance, other.capacitance);
                }
            }
        }
    }
}

#[cfg(test)]
mod qc_legacy_contracts {
    use super::*;
    #[test]
    #[ignore = "requires an explicitly selected absent/partial/malformed QC module in its own process"]
    fn unusable_optional_extension_preserves_legacy_dc_before_and_after_refusal() {
        let model = Model::new(1, &[], 27., 1e-12).unwrap();
        let bias = vec![0.; model.nodes().len()];
        let before = model.evaluate(&bias).unwrap();
        assert!(!matches!(model.dynamic_capability(), Ok(Some(_))));
        assert!(matches!(
            model.evaluate_dynamic(&bias),
            Err(Error::Unavailable(_))
        ));
        let after = model.evaluate(&bias).unwrap();
        assert_eq!(before.currents, after.currents);
        assert_eq!(before.jacobian, after.jacobian);
    }
}

#[cfg(test)]
mod qc_parallel_contracts {
    use super::*;
    #[test]
    #[ignore = "requires trusted QC module; distinct models share the module-global owner lock"]
    fn independent_prepared_models_serialize_complete_dynamic_calls() {
        let barrier = std::sync::Arc::new(std::sync::Barrier::new(2));
        let mut threads = Vec::new();
        for polarity in [-1, 1] {
            let parameters = [
                ("rcx", 1.),
                ("rci", 2.),
                ("rbx", 3.),
                ("rbi", 4.),
                ("re", 1.),
                ("rs", 2.),
                ("rbp", 5.),
                ("td", 2e-11),
                ("cje", 1e-12),
                ("cjc", 2e-12),
            ]
            .map(|(name, value)| Parameter {
                scope: Scope::Model,
                name: name.into(),
                value: Value::Real(value),
            });
            let model = Model::new(polarity, &parameters, 27., 0.).unwrap();
            let bias: Vec<_> = model
                .nodes()
                .iter()
                .map(|name| {
                    f64::from(polarity)
                        * match name.as_str() {
                            "c" | "collector" | "collCI" => 1.1,
                            "b" | "base" | "baseBI" => 0.65,
                            _ => 0.,
                        }
                })
                .collect();
            let expected = model.evaluate_dynamic(&bias).unwrap();
            let barrier = barrier.clone();
            threads.push(std::thread::spawn(move || {
                for _ in 0..32 {
                    barrier.wait();
                    let actual = model.evaluate_dynamic(&bias).unwrap();
                    assert_eq!(actual.currents, expected.currents);
                    assert_eq!(actual.jacobian, expected.jacobian);
                    assert_eq!(actual.charges, expected.charges);
                    assert_eq!(actual.capacitance, expected.capacitance);
                }
            }));
        }
        for thread in threads {
            thread.join().unwrap();
        }
    }
}
