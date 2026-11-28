use circuit_simulator::waveform::Waveform;
use serde_json::{json, Value};
use proptest::prelude::*;

fn wave(expression: Value) -> Waveform {
    serde_json::from_value(json!({"kind":"time_expression","expression":expression}))
        .expect("typed time expression must deserialize")
}

#[test]
fn time_is_the_actual_seconds_argument_including_tiny_and_large_scales() {
    let w = wave(json!({"op":"multiply","left":{"op":"constant","value":10.0},"right":{"op":"input"}}));
    w.validate().unwrap();
    for t in [0.0, 1e-12, 0.003, 1.0, 1e6] {
        assert_eq!(w.at(t).unwrap(), 10.0 * t);
    }
    assert!(w.breakpoints().is_empty());
    assert!(w.at(-1.0).is_err());
    assert!(w.at(f64::NAN).is_err());
}

#[test]
fn exponential_current_agrees_with_its_independent_analytic_source_law() {
    let w = wave(json!({"op":"multiply","left":{"op":"multiply","left":{"op":"constant","value":10.0},"right":{"op":"input"}},
        "right":{"op":"exp","argument":{"op":"multiply","left":{"op":"constant","value":-5.0},"right":{"op":"input"}}}}));
    for i in 0..=200 {
        let t = i as f64 / 10_000.0;
        assert!((w.at(t).unwrap() - 10.0 * t * (-5.0 * t).exp()).abs() <= 1e-15);
    }
}

#[test]
fn domain_failure_at_a_real_trial_is_not_substituted_with_zero() {
    let w = wave(json!({"op":"divide","left":{"op":"constant","value":1.0},"right":{"op":"add","left":{"op":"constant","value":1.0},"right":{"op":"multiply","left":{"op":"constant","value":-1.0},"right":{"op":"input"}}}}));
    assert_eq!(w.at(0.0).unwrap(), 1.0);
    assert!(w.at(1.0).is_err());
    let overflow = wave(json!({"op":"exp","argument":{"op":"input"}}));
    assert!(overflow.at(1000.0).is_err());
}

#[test]
fn discontinuities_without_a_breakpoint_contract_are_refused() {
    for op in ["floor", "ceil", "truncate", "abs"] {
        let w = wave(json!({"op":op,"argument":{"op":"input"}}));
        assert!(w.validate().is_err(), "{op} must not silently lose corners");
    }
}

#[test]
fn time_wire_rejects_unknown_fields_and_overbudget_trees() {
    assert!(serde_json::from_value::<Waveform>(json!({"kind":"time_expression","expression":{"op":"input"},"script":"anything"})).is_err());
    let mut expression = json!({"op":"input"});
    for _ in 0..65 { expression = json!({"op":"exp","argument":expression}); }
    let parsed = serde_json::from_value::<Waveform>(json!({"kind":"time_expression","expression":expression}));
    assert!(parsed.is_err() || parsed.unwrap().validate().is_err());
}

proptest! {
    #![proptest_config(ProptestConfig::with_cases(64))]
    #[test]
    fn a_nanosecond_scale_law_keeps_seconds_as_the_runtime_input(nanoseconds in 0_u32..1_000_000) {
        let w = wave(json!({"op":"sin","argument":{"op":"multiply","left":{"op":"constant","value":1e9},"right":{"op":"input"}}}));
        // Integer radians are independent of the seconds-to-nanoseconds
        // conversion in the expression; allow only its bounded roundoff here.
        let expected = (nanoseconds as f64).sin();
        let actual = w.at(nanoseconds as f64 * 1e-9).unwrap();
        prop_assert!((actual - expected).abs() < 1e-9);
    }
}
