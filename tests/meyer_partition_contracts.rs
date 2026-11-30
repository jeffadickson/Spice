//! Independent Meyer partition values, terminal symmetries and active-law admission.
use circuit_simulator::mos1::Mos1Model;

fn model(p: bool, oxide: f64, gamma: f64) -> Mos1Model {
    Mos1Model { p_channel:p, oxide_farads:oxide, threshold_volts:if p {-0.75}else{0.75},
        beta_amps_per_volt_squared:1e-3, body_effect_sqrt_volts:gamma,
        surface_potential_volts:0.5, channel_length_modulation_per_volt:0. }
}
fn witness(gate: f64, drain: f64, bulk: f64, gamma: f64, expected: [f64;3]) {
    for p in [false,true] {for reversed in [false,true] {for origin in [-1.,0.,2.] {
        let mut v=[origin+drain,origin+gate,origin,origin+bulk];
        if reversed {v.swap(0,2);}
        if p {v=v.map(|x|-x);}
        let actual=model(p,108.,gamma).meyer(v).unwrap();
        let mut expected=expected.map(|c|108.*c);
        if reversed {expected.swap(0,1);}
        for (a,b) in actual.into_iter().zip(expected) {
            assert!(a.is_finite() && a>=0. && (a-b).abs()<1e-10,"{v:?}: {a} versus {b}");
        }
    }}}
}

#[test]
fn accumulation_depletion_and_weak_inversion_have_independent_capacitances() {
    witness(-0.25,0.5,0.,0.,[0.,0.,1.]);
    witness(0.375,0.5,0.,0.,[0.,0.,0.75]);
    witness(0.625,0.5,0.,0.,[1./3.,0.,0.25]);
    // The 25mV floor remains active below threshold. This is not a
    // channel-current saturation voltage or a globally integrable charge law.
    witness(0.625,0.0125,0.,0.,[8./27.,5./27.,0.25]);
}
#[test]
fn inversion_zero_drain_triode_and_saturation_match_closed_values() {
    witness(1.75,0.,0.,0.,[0.5,0.5,0.]);
    witness(1.75,0.5,0.,0.,[16./27.,10./27.,0.]);
    witness(1.75,1.,0.,0.,[2./3.,0.,0.]);
    witness(1.75,1.5,0.,0.,[2./3.,0.,0.]);
}
#[test]
fn reverse_body_bias_uses_the_effective_source_threshold() {
    // phi=.5, Vbs=-1.5, gamma=sqrt(2): threshold rises by exactly1V
    // in real arithmetic, leaving Vov=1V and the same half-saturation partition.
    witness(2.75,0.5,-1.5,2_f64.sqrt(),[16./27.,10./27.,0.]);
}
#[test]
fn active_partition_refuses_each_nonfinite_bias_and_finite_difference_overflow() {
    let m=model(false,1.,0.);
    for terminal in 0..4 {for bad in [f64::NAN,f64::INFINITY,f64::NEG_INFINITY] {
        let mut v=[0.5,1.75,0.,0.];v[terminal]=bad;assert!(m.meyer(v).is_err());
    }}
    // Isolate Vds overflow with finite overdrive and zero body bias, so
    // sibling validation does not mask an inverted disjunctive admission guard.
    assert!(m.meyer([f64::MAX,-f64::MAX,-f64::MAX,-f64::MAX]).is_err());
}
#[test]
fn zero_oxide_is_a_finite_static_control() {
    for p in [false,true] {assert_eq!(model(p,0.,0.).meyer([0.5,1.75,0.,0.]).unwrap(),[0.;3]);}
}
#[test]
fn generated_triode_profiles_follow_an_independent_polynomial_partition() {
    use proptest::{prelude::*,test_runner::{Config,RngSeed,TestRunner}};
    let cfg=Config{cases:64,rng_seed:RngSeed::Fixed(2026112915),failure_persistence:None,..Default::default()};
    TestRunner::new(cfg).run(&(any::<bool>(),any::<bool>(),0_i32..4,-12_i32..5,-8_i32..9),|(p,reverse,k,c,o)|{
        let ratio=f64::from(k)/4.;let oxide=2_f64.powi(c);let origin=f64::from(o)/4.;
        let mut v=[origin+ratio,origin+1.75,origin,origin];if reverse{v.swap(0,2);}if p{v=v.map(|x|-x);}
        let actual=model(p,oxide,0.).meyer(v).unwrap();
        // Algebraically expanded reference, independent of production's
        // squared normalized-voltage-difference implementation.
        let denominator=4.-4.*ratio+ratio*ratio;
        let mut expected=[oxide*(2./3.)*(3.-2.*ratio)/denominator,
            oxide*(2./3.)*(3.-4.*ratio+ratio*ratio)/denominator,0.];
        if reverse{expected.swap(0,1);}
        for (a,b) in actual.into_iter().zip(expected){prop_assert!(a.is_finite()&&a>=0.&&a<=oxide);prop_assert!((a-b).abs()<1e-12*oxide);}
        Ok(())
    }).unwrap();
}
