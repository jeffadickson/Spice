//! Owner-boundary checks use native F/J plus independent series-resistor laws.
use spice_bsim1_host::{Model, Parameter, Scope, Value};
fn model(polarity: i32) -> Model {
    let mut parameters = Vec::new();
    for (scope, name, value) in [
        (Scope::Model, "rsh", 35.),
        (Scope::Model, "muz", 500.),
        (Scope::Model, "tox", 0.03),
        (Scope::Model, "vfb", -1.),
        (Scope::Model, "phi", 0.8),
        (Scope::Model, "k1", 0.5),
        (Scope::Instance, "w", 50e-6),
        (Scope::Instance, "l", 10e-6),
        (Scope::Instance, "nrd", 2.),
        (Scope::Instance, "nrs", 3.),
        (Scope::Instance, "m", 2.),
    ] {
        parameters.push(Parameter {
            scope,
            name: name.into(),
            value: Value::CatalogNumber(value),
        });
    }
    Model::new(polarity, &parameters, 27., 1e-4).unwrap()
}
#[test]
fn malformed_owner_input_is_rejected_before_native_loading() {
    assert!(Model::new(0, &[], 27., 1e-12).is_err());
    assert!(Model::new(1, &[], f64::NAN, 1e-12).is_err());
    assert!(
        Model::new(
            1,
            &[Parameter {
                scope: Scope::Model,
                name: "tox".into(),
                value: Value::Real(f64::INFINITY)
            }],
            27.,
            1e-12
        )
        .is_err()
    );
}
#[test]
#[ignore = "requires explicit trusted Windows x64 BSIM1 provider and existing E log directory"]
fn full_node_currents_and_true_jacobian_obey_independent_laws() {
    for polarity in [-1, 1] {
        let m = model(polarity);
        assert_eq!(m.nodes(), ["d", "g", "s", "b", "drain", "source"]);
        let v = [0.05, 1.5, 0., -0.2, 0.04, 0.01].map(|v| v * f64::from(polarity));
        let result = m.evaluate(&v).unwrap();
        // Parallel multiplicity M scales both physical series conductances.
        assert!((result.currents[0] - (v[0] - v[4]) * (2. / 70.)).abs() < 1e-15);
        assert!((result.currents[2] - (v[2] - v[5]) * (2. / 105.)).abs() < 1e-15);
        assert!(result.currents.iter().sum::<f64>().abs() < 1e-14);
        for column in 0..6 {
            let mut lo = v;
            let mut hi = v;
            let step = 1e-6;
            lo[column] -= step;
            hi[column] += step;
            let a = m.evaluate(&lo).unwrap();
            let b = m.evaluate(&hi).unwrap();
            for row in 0..6 {
                let fd = (b.currents[row] - a.currents[row]) / (2. * step);
                let actual = result.jacobian[row * 6 + column];
                assert!(
                    (fd - actual).abs() <= 1e-10 + 1e-5 * actual.abs(),
                    "polarity{polarity} row{row} col{column}: {fd} versus {actual}"
                );
            }
        }
    }
}
#[test]
#[ignore = "requires explicit trusted Windows x64 BSIM1 provider and existing E log directory"]
fn rejected_trial_reprepares_without_corrupting_future_current() {
    let m = model(1);
    let v = [0.05, 1.5, 0., -0.2, 0.04, 0.01];
    let before = m.evaluate(&v).unwrap();
    assert!(m.evaluate(&[0.; 5]).is_err());
    assert!(m.evaluate(&[f64::NAN; 6]).is_err());
    let mut invalid = v;
    invalid[3] = 1e300;
    assert!(
        m.evaluate(&invalid).is_err(),
        "native physical-domain failure required"
    );
    let after = m.evaluate(&v).unwrap();
    assert_eq!(
        before
            .currents
            .iter()
            .map(|v| v.to_bits())
            .collect::<Vec<_>>(),
        after
            .currents
            .iter()
            .map(|v| v.to_bits())
            .collect::<Vec<_>>()
    );
    assert_eq!(
        before
            .jacobian
            .iter()
            .map(|v| v.to_bits())
            .collect::<Vec<_>>(),
        after
            .jacobian
            .iter()
            .map(|v| v.to_bits())
            .collect::<Vec<_>>()
    );
}
