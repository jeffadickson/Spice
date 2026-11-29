//! Public audit chronology, independently specified as an ordered in-range pair.
use circuit_simulator::{audit::{self,AuditOptions},configured::{Method,TransientConfig},
    error::ErrorCode,netlist::parse,transient::Sample};

fn check(before:f64,after:f64)->circuit_simulator::error::SimResult<audit::AuditReport> {
    let circuit=parse("* Steady state\nV1 out 0 .75\nR1 out 0 2\n.end").unwrap();
    let config=TransientConfig{stop_s:2.,max_step_s:2.,method:Method::Trapezoidal,..Default::default()};
    // The same analytically balanced state at both endpoints isolates time
    // admission. Empty overrides avoid secondary waveform-time validation;
    // no storage element introduces an unrelated division-by-zero rejection.
    let state=|time_s|Sample{time_s,values:vec![0.75,-0.375]};
    audit::configured_step(&circuit,&state(before),&state(after),&config,AuditOptions::default())
}

#[test]
fn positive_steps_and_the_inclusive_stop_are_admitted() {
    for (before,after) in [(0.,0.25),(0.25,2.),(0.,2.),(-0.,0.25),(0.,f64::from_bits(1))] {
        assert!(!check(before,after).unwrap().has_failures());
    }
}

#[test]
fn malformed_chronology_refuses_without_secondary_model_or_source_guards() {
    for (before,after) in [(-0.25,0.),(0.5,0.5),(0.75,0.5),(0.,-0.),(0.,2.25),
        (f64::NAN,1.),(f64::INFINITY,1.),(f64::NEG_INFINITY,1.),
        (0.,f64::NAN),(0.,f64::INFINITY),(0.,f64::NEG_INFINITY),
        (-f64::MAX,f64::MAX),(f64::MAX,-f64::MAX)] {
        assert_eq!(check(before,after).unwrap_err().code,ErrorCode::InvalidInput);
    }
}

#[test]
fn independently_ordered_range_spec_matches_seeded_binary64_inputs() {
    use proptest::{prelude::*,test_runner::{Config,RngSeed,TestRunner}};
    let raw=(any::<u64>(),any::<u64>()).prop_map(|(a,b)|(f64::from_bits(a),f64::from_bits(b)));
    let positive=(0_i16..128,1_i16..128).prop_map(|(a,h)|(f64::from(a)/128.,f64::from(a+h)/128.));
    let strategy=prop_oneof![raw,positive];
    let config=Config{cases:64,rng_seed:RngSeed::Fixed(2026112907),failure_persistence:None,..Config::default()};
    TestRunner::new(config).run(&strategy,|(before,after)| {
        // The normative time domain and strict ordering are independent of
        // the implementation's finite-difference/compound-error predicate.
        let wanted=(0.0..=2.0).contains(&before)&&(0.0..=2.0).contains(&after)
            && after.partial_cmp(&before)==Some(std::cmp::Ordering::Greater);
        let result=check(before,after);
        prop_assert_eq!(result.as_ref().is_ok_and(|report|!report.has_failures()),wanted);
        Ok(())
    }).unwrap();
}
