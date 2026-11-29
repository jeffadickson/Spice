//! Manufactured dyadic states distinguish correct audit metrics from merely passing statuses.
use circuit_simulator::{audit::{self,AuditOptions},configured::{Method,TransientConfig},
    netlist::parse,transient::Sample};

fn report(source_current_offset:f64,options:AuditOptions)->audit::AuditReport {
    // L di/dt = 2*(3/32)/(1/4) = 3/4 V exactly. Branch order is V1,L1.
    let circuit=parse("Ramp\nV1 out 0 .75\nL1 out 0 2\n.end").unwrap();
    let before=Sample{time_s:0.,values:vec![0.75,-0.5+source_current_offset,0.5]};
    let after=Sample{time_s:0.25,values:vec![0.75,-0.59375+source_current_offset,0.59375]};
    let config=TransientConfig{stop_s:0.25,max_step_s:0.25,method:Method::Trapezoidal,..Default::default()};
    audit::configured_step(&circuit,&before,&after,&config,options).unwrap()
}

#[test]
fn inductor_constraint_reports_the_dimensional_absolute_plus_relative_bound() {
    let options=AuditOptions{voltage_absolute_v:0.125,relative:0.25,..Default::default()};
    let evidence=report(0.,options);
    assert!(!evidence.has_failures());
    let check=evidence.checks.iter().find(|c|c.id=="constraint:L1").unwrap();
    // Both independent voltage magnitudes are 3/4: 1/8 + (1/4)*(3/2) = 1/2 V.
    // A unit-sum fixture would mask multiplication-to-division at this boundary.
    assert_eq!(check.discrepancy,Some(0.));
    assert_eq!(check.tolerance,Some(0.5));
    assert_eq!(check.unit,"V");
}

#[test]
fn energy_reports_signed_unbalanced_work_and_sum_of_absolute_terms() {
    // Deliberately inconsistent source current is a negative physical control.
    assert!(report(0.125,AuditOptions::default()).has_failures());
    let options=AuditOptions{energy_absolute_j:0.03125,relative:0.25,..Default::default()};
    let evidence=report(0.125,options);
    let check=evidence.checks.iter().find(|c|c.id=="trap_energy_balance").unwrap();
    // Source work -81/1024 J; magnetic storage +105/1024 J. The
    // discrepancy is +24/1024 J, scale is186/1024 J, bound is314/4096 J.
    assert_eq!(check.discrepancy,Some(24./1024.));
    assert_eq!(check.tolerance,Some(314./4096.));
    assert_eq!(check.unit,"J");
}

#[test]
fn signed_source_work_matches_independent_dyadic_perturbations() {
    use proptest::{prelude::*,test_runner::{Config,RngSeed,TestRunner}};
    let config=Config{cases:64,rng_seed:RngSeed::Fixed(2026112905),failure_persistence:None,..Config::default()};
    TestRunner::new(config).run(&(-64_i32..65),|raw| {
        let offset=f64::from(raw)/1024.;
        let evidence=report(offset,AuditOptions::default());
        let check=evidence.checks.iter().find(|c|c.id=="trap_energy_balance").unwrap();
        // Deliberately changed source work is h*V*offset; magnetic state is fixed.
        prop_assert_eq!(check.discrepancy,Some(3.*offset/16.));
        Ok(())
    }).unwrap();
}
