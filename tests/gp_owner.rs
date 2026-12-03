use spice_gp_host::{Error, Model, Parameter, Scope, Value};
fn parameters() -> Vec<Parameter> {
    [
        ("is", 1e-14),
        ("bf", 150.),
        ("br", 4.),
        ("ikf", 0.1),
        ("ikr", 0.2),
        ("ise", 1e-14),
        ("ne", 1.7),
        ("isc", 1e-14),
        ("nc", 2.),
        ("nk", 0.9),
        ("rb", 2.),
        ("rbm", 2.),
        ("rc", 1.),
        ("re", 0.1),
    ]
    .into_iter()
    .map(|(n, v)| Parameter {
        scope: Scope::Model,
        name: n.into(),
        value: Value::Real(v),
    })
    .collect()
}
#[test]
fn invalid_owner_inputs_are_rejected_before_code_loading() {
    for polarity in [0, 2] {
        assert!(matches!(
            Model::new(polarity, &[], 27., 1e-12),
            Err(Error::InvalidInput(_))
        ));
    }
    for n in ["", "npn", "pnp", "a\0b"] {
        assert!(matches!(
            Model::new(
                1,
                &[Parameter {
                    scope: Scope::Model,
                    name: n.into(),
                    value: Value::Real(1.)
                }],
                27.,
                1e-12
            ),
            Err(Error::InvalidInput(_))
        ));
    }
    assert!(Model::new(1, &[], f64::NAN, 1e-12).is_err());
    assert!(Model::new(1, &[], 27., -1.).is_err());
}
#[test]
fn missing_provider_refuses_in_an_isolated_process() {
    if std::env::var_os("GP_MISSING_CHILD").is_some() {
        assert!(matches!(
            Model::new(1, &[], 27., 1e-12),
            Err(Error::Unavailable(_))
        ));
    } else {
        let status = std::process::Command::new(std::env::current_exe().unwrap())
            .args([
                "--exact",
                "missing_provider_refuses_in_an_isolated_process",
                "--nocapture",
            ])
            .env_remove("SPICE_GP_HOST")
            .env("GP_MISSING_CHILD", "1")
            .status()
            .unwrap();
        assert!(status.success());
    }
}
#[test]
#[ignore = "requires trusted GP provider"]
fn complete_physical_metadata_fd_and_failed_trial_recreation() {
    for polarity in [-1, 1] {
        let m = Model::new(polarity, &parameters(), 27., 1e-12).unwrap();
        assert_eq!(m.nodes(), ["c", "b", "e", "s", "collCX", "base", "emitter"]);
        assert_eq!(m.intrinsic_nodes()[..3], [4, 5, 6]);
        assert_eq!(m.profile().true_jacobian, 1);
        assert_eq!(m.profile().charge_available, 0);
        let v = [1.5, 0.68, 0., -0.1, 1.49, 0.65, 0.001].map(|x| x * f64::from(polarity));
        let a = m.evaluate(&v).unwrap();
        assert!(a.currents.iter().sum::<f64>().abs() < 1e-12);
        for c in 0..v.len() {
            let h = 1e-6;
            let mut lo = v;
            let mut hi = v;
            lo[c] -= h;
            hi[c] += h;
            let l = m.evaluate(&lo).unwrap();
            let u = m.evaluate(&hi).unwrap();
            for row in 0..v.len() {
                let fd = (u.currents[row] - l.currents[row]) / (2. * h);
                let g = a.jacobian[row * v.len() + c];
                assert!(
                    (fd - g).abs() < 1e-9 + 1e-5 * g.abs(),
                    "{row}/{c}: {fd} != {g}"
                );
            }
        }
        let mut bad = v;
        bad[5] = f64::from(polarity) * 1000.;
        assert!(m.evaluate(&bad).is_err());
        let after = m.evaluate(&v).unwrap();
        assert_eq!(a.currents, after.currents);
        assert_eq!(a.jacobian, after.jacobian);
    }
}
#[test]
#[ignore = "requires trusted GP provider"]
fn native_alias_duplicates_and_rco_are_explicit_refusals() {
    let mut p = parameters();
    p.push(Parameter {
        scope: Scope::Model,
        name: "va".into(),
        value: Value::Real(20.),
    });
    p.push(Parameter {
        scope: Scope::Model,
        name: "vaf".into(),
        value: Value::Real(20.),
    });
    assert!(Model::new(1, &p, 27., 1e-12).is_err());
    let mut p = parameters();
    p.push(Parameter {
        scope: Scope::Model,
        name: "rco".into(),
        value: Value::Real(0.),
    });
    assert!(matches!(
        Model::new(1, &p, 27., 1e-12),
        Err(Error::Native { code: 4, .. })
    ));
}

#[test]
fn explicit_classic_level_selector_is_validated_before_loading() {
    assert!(matches!(
        Model::new(
            1,
            &[Parameter {
                scope: Scope::Model,
                name: "level".into(),
                value: Value::Real(2.)
            }],
            27.,
            1e-12
        ),
        Err(Error::Native { code: 4, .. })
    ));
}
#[test]
#[ignore = "requires GP same-module metadata forwarding fixtures"]
fn malformed_native_metadata_refuses_in_separate_processes() {
    if let Ok(kind) = std::env::var("GP_BAD_METADATA_CHILD") {
        let result = Model::new(1, &parameters(), 27., 1e-12);
        match kind.as_str() {
            "bad-profile" => assert!(matches!(result, Err(Error::Native { code: 4, .. }))),
            _ => assert!(matches!(result, Err(Error::Unavailable(_)))),
        }
    } else {
        let folder =
            std::env::var("SPICE_GP_TEST_MODULE_ROOT").expect("explicit fixture folder required");
        let reference = std::env::var("SPICE_GP_HOST").unwrap();
        for kind in ["bad-abi", "bad-profile", "bad-intrinsic"] {
            let path = std::path::Path::new(&folder).join(format!("{kind}.dll"));
            assert!(path.is_file());
            let status = std::process::Command::new(std::env::current_exe().unwrap())
                .args([
                    "--exact",
                    "malformed_native_metadata_refuses_in_separate_processes",
                    "--ignored",
                    "--nocapture",
                ])
                .env("GP_BAD_METADATA_CHILD", kind)
                .env("SPICE_GP_HOST", path)
                .env("SPICE_GP_REFERENCE", &reference)
                .status()
                .unwrap();
            assert!(status.success(), "{kind}");
        }
    }
}

#[test]
#[ignore = "requires trusted ABI1.1 GP provider"]
fn effective_instance_temperature_preserves_native_override_priority() {
    for polarity in [-1, 1] {
        for (temp, delta, expected) in [
            (None, None, 300.15),
            (None, Some(40.), 340.15),
            (None, Some(-20.), 280.15),
            (Some(125.), None, 398.15),
            (Some(50.), Some(40.), 323.15),
        ] {
            let mut p = parameters();
            p.push(Parameter {
                scope: Scope::Model,
                name: "tnom".into(),
                value: Value::Real(25.),
            });
            for (name, value) in [("temp", temp), ("dtemp", delta)] {
                if let Some(value) = value {
                    p.push(Parameter {
                        scope: Scope::Instance,
                        name: name.into(),
                        value: Value::Real(value),
                    });
                }
            }
            let model = Model::new(polarity, &p, 27., 1e-12).unwrap();
            assert!((model.profile().temperature_kelvin - expected).abs() < 1e-12);
            assert!((model.profile().nominal_kelvin - 298.15).abs() < 1e-12);
        }
    }
}

#[test]
#[ignore = "requires explicit historical GP module in isolated child"]
fn historical_temperature_metadata_abi_is_refused() {
    if std::env::var_os("GP_LEGACY_ABI_CHILD").is_some() {
        assert!(matches!(
            Model::new(1, &parameters(), 27., 1e-12),
            Err(Error::Unavailable(_))
        ));
    } else {
        let module =
            std::env::var("SPICE_GP_LEGACY_HOST").expect("explicit historical module required");
        let status = std::process::Command::new(std::env::current_exe().unwrap())
            .args([
                "--exact",
                "historical_temperature_metadata_abi_is_refused",
                "--ignored",
            ])
            .env("GP_LEGACY_ABI_CHILD", "1")
            .env("SPICE_GP_HOST", module)
            .status()
            .unwrap();
        assert!(status.success());
    }
}
