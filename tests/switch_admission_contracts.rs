//! Admission boundaries for the documented bounded VSWITCH profile.
//! These checks qualify model admission, not arbitrary switch-circuit convergence.
use circuit_simulator::{pspice_switch::SwitchModel,error::ErrorCode};
use proptest::prelude::*;

fn model()->SwitchModel {SwitchModel{ron:1.,roff:1000.,von:1.,voff:-1.}}
fn rejected(m:SwitchModel){assert_eq!(m.validate().unwrap_err().code,ErrorCode::InvalidInput);}

#[test]
fn documented_resistance_and_threshold_span_limits_are_inclusive() {
    let cases=[SwitchModel{ron:0.001,..model()},SwitchModel{ron:1000.,..model()},
        SwitchModel{roff:1e12,..model()},SwitchModel{von:1e-12,voff:0.,..model()},
        SwitchModel{von:-1e-12,voff:0.,..model()}];
    for m in cases {m.validate().expect("admitted SI profile boundary");}
    // Equal endpoint resistances are a constant-resistance switch, not an
    // invalid hysteresis request. Either control orientation remains admitted.
    SwitchModel{ron:1000.,roff:1000.,von:-1.,voff:1.}.validate().unwrap();
}

#[test]
fn nearest_outside_values_and_each_nonfinite_field_are_rejected() {
    rejected(SwitchModel{ron:f64::from_bits(0.001f64.to_bits()-1),..model()});
    rejected(SwitchModel{roff:f64::from_bits(1e12f64.to_bits()+1),..model()});
    rejected(SwitchModel{ron:2.,roff:1.,..model()});
    rejected(SwitchModel{von:f64::from_bits(1e-12f64.to_bits()-1),voff:0.,..model()});
    rejected(SwitchModel{von:0.,voff:0.,..model()});
    rejected(SwitchModel{von:f64::MAX,voff:-f64::MAX,..model()});
    for bad in [f64::NAN,f64::INFINITY,f64::NEG_INFINITY] {
        for m in [SwitchModel{ron:bad,..model()},SwitchModel{roff:bad,..model()},
            SwitchModel{von:bad,..model()},SwitchModel{voff:bad,..model()}] {rejected(m);}
    }
}

proptest! {
    #![proptest_config(ProptestConfig::with_cases(64))]
    #[test]
    fn symmetric_separated_thresholds_are_valid_for_both_orientations(
        voltage_exp in -16i32..16,resistance_exp in 0i32..10,ratio_exp in 0i32..20) {
        let volts=2f64.powi(voltage_exp);let ron=2f64.powi(resistance_exp);
        for sign in [-1.,1.] {
            let m=SwitchModel{ron,roff:ron*2f64.powi(ratio_exp),von:sign*volts,voff:-sign*volts};
            prop_assert!(m.validate().is_ok());
        }
    }
}
