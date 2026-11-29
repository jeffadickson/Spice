//! Public Newton boundary contracts with independent inverse-Shockley and admission oracles.
use circuit_simulator::{backend::DenseLu,backend_faer::FaerSparseLu,compile::compile,
    error::{ErrorCode,SimError,SimResult},linalg::{LinearSolver,Matrix},netlist::parse,
    newton::{self,NewtonOptions}};
use std::sync::atomic::{AtomicUsize,Ordering};
use proptest::prelude::*;

// Positive currents make the unconstrained first correction much larger than
// the two-thermal-voltage ceiling. Correct reporting must include that clipped
// full-alpha trial, not only later line-search halvings.
fn check_damped_root(amps:f64,vt:f64) {
    let plan=compile(&parse(&format!("I1 0 x {amps:e}\nD1 x 0 1e-12 {vt:e}")).unwrap()).unwrap();
    let expected=vt*(amps/1e-12).ln_1p();
    for provider in [&DenseLu as &dyn LinearSolver,&FaerSparseLu] {
        let (actual,report)=newton::solve_backward_euler_step(&plan,provider,Default::default(),&[0.],1e-6,plan.rhs()).unwrap();
        assert!((actual[0]-expected).abs()<1e-8,"inverse Shockley {}",provider.name());
        assert!((1e-12*(actual[0]/vt).exp_m1()-amps).abs()<2e-12);
        assert!(report.damped_steps>0,"first accepted thermal-limited trial must be counted");
        assert!(report.damped_steps<=report.iterations);
        assert_eq!(report.linear_solves,report.iterations);
    }
}
#[test]
fn thermal_limited_first_trials_are_reported_in_dynamic_newton() {
    for amps in [1e-5,1e-3] {for vt in [0.02,0.04] {check_damped_root(amps,vt);}}
}
proptest! {
    #![proptest_config(ProptestConfig {cases:64,
        rng_seed:proptest::test_runner::RngSeed::Fixed(2026112904),..ProptestConfig::default()})]
    #[test]
    fn bounded_forward_roots_retain_damping_evidence(n in 1u32..65,t in 20u32..41) {
        check_damped_root(n as f64*1e-5,t as f64*1e-3);
    }
}

// This provider is an admission sentinel, not a numerical-solver substitute:
// a valid history reaches it; an out-of-bound history must reject before it.
struct AdmissionSentinel(AtomicUsize);
impl LinearSolver for AdmissionSentinel {
    fn name(&self)->&'static str {"history_admission_sentinel"}
    fn solve(&self,_a:&Matrix,_b:&[f64])->SimResult<Vec<f64>> {
        self.0.fetch_add(1,Ordering::SeqCst);
        Err(SimError::new(ErrorCode::NumericalFailure,"admission sentinel reached"))
    }
}
#[test]
fn algebraic_history_accepts_equality_but_rejects_the_next_float() {
    let plan=compile(&parse("V1 x 0 0\nR1 x 0 1000").unwrap()).unwrap();
    // With zero reference, the tolerance floor gives 1/8 + (1/2)*(1/8) = 3/16.
    let tolerance=0.125_f64; let boundary=0.1875_f64;
    let options=NewtonOptions{voltage_absolute_tolerance:tolerance,relative_tolerance:0.5,..Default::default()};
    for history in [boundary/2.,boundary,f64::from_bits(boundary.to_bits()+1)] {
        let provider=AdmissionSentinel(AtomicUsize::new(0));
        let error=newton::solve_trapezoidal_step(&plan,&provider,options,&[history,0.],1e-6,plan.rhs(),plan.rhs()).unwrap_err();
        if history<=boundary {
            assert_eq!(provider.0.load(Ordering::SeqCst),1);
            assert_eq!(error.code,ErrorCode::NumericalFailure);
            assert_eq!(error.message,"admission sentinel reached");
        } else {
            assert_eq!(provider.0.load(Ordering::SeqCst),0);
            assert_eq!(error.code,ErrorCode::InvalidInput);
            assert!(error.message.contains("algebraic voltage constraint"));
        }
    }
}
#[test]
fn stationary_dynamic_history_has_no_damping_or_provider_work() {
    let plan=compile(&parse("R1 x 0 1000").unwrap()).unwrap();
    let provider=AdmissionSentinel(AtomicUsize::new(0));
    let (actual,report)=newton::solve_backward_euler_step(&plan,&provider,Default::default(),&[0.],1e-6,plan.rhs()).unwrap();
    assert_eq!(actual,vec![0.]);assert_eq!(provider.0.load(Ordering::SeqCst),0);
    assert_eq!(report.iterations,0);assert_eq!(report.damped_steps,0);assert_eq!(report.linear_solves,0);
}



#[test]
fn trapezoidal_model_admission_isolated_channels_distinguish_both_predicate_sides() {
    use circuit_simulator::{circuit::Element,ids::NodeId,mos1::Mos1Model};
    // A mixed positive/zero-oxide fixture masks != versus == because both any()
    // predicates are true. Isolate each side before retaining the mixed control.
    for oxides in [&[0.0][..],&[1e-12][..],&[0.0,1e-12][..]] {
        let mut circuit=parse("VD d 0 0\nVG g 0 0").unwrap();
        for (index,&oxide) in oxides.iter().enumerate() {
            circuit.elements.push(Element::Mos1Channel{id:format!("M{index}"),p:NodeId(1),n:NodeId(0),gate:NodeId(2),bulk:NodeId(0),
                model:Mos1Model{p_channel:false,oxide_farads:oxide,threshold_volts:0.7,beta_amps_per_volt_squared:1e-4,
                    body_effect_sqrt_volts:0.,surface_potential_volts:0.6,channel_length_modulation_per_volt:0.}});
        }
        let plan=compile(&circuit).unwrap();let previous=vec![0.;plan.unknown_count()];
        let provider=AdmissionSentinel(AtomicUsize::new(0));
        let result=newton::solve_trapezoidal_step(&plan,&provider,Default::default(),&previous,1e-6,plan.rhs(),plan.rhs());
        if oxides.len()==1&&oxides[0]==0. {
            let (actual,report)=result.expect("Zero intrinsic charge is an admitted stationary profile");
            assert_eq!(actual,previous);assert_eq!(report.iterations,0);
        } else {
            let error=result.unwrap_err();assert_eq!(error.code,ErrorCode::Unsupported);
            assert!(error.message.contains("native/Meyer charge"));
        }
        assert_eq!(provider.0.load(Ordering::SeqCst),0);
    }
}
