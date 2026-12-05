//! Public recovery-profile conformance against a prescribed Shockley/load-line root.
use circuit_simulator::{backend::DenseLu,backend_faer::FaerSparseLu,compile::compile,
    linalg::LinearSolver,netlist::parse,newton::{self,NewtonOptions,RecoveryProfile}};

fn check(target:f64,resistance:f64,extra_nodes:usize) {
    let vt=0.025;let saturation=1e-16;
    // Prescribe the physical root independently, then construct the source
    // from Kirchhoff's law. No solver result defines the expected answer.
    let current=saturation*(target/vt).exp_m1();
    let source=target+resistance*current;
    let mut deck=format!("* Prescribed PN root\nV1 s 0 {source:.17e}\nR1 s x {resistance:.17e}\nD1 x 0 {saturation:.17e} {vt:.17e}\n");
    for i in 0..extra_nodes {deck.push_str(&format!("Rz{i} z{i} 0 1k\n"));}
    deck.push_str(".end\n");
    let plan=compile(&parse(&deck).unwrap()).unwrap();
    for profile in [RecoveryProfile::Conservative,RecoveryProfile::PnCriticalToleranceBand] {
        for solver in [&DenseLu as &dyn LinearSolver,&FaerSparseLu] {
            let options=NewtonOptions{recovery_profile:profile,..Default::default()};
            let (values,report)=newton::solve(&plan,solver,options).unwrap();
            assert!((values[0]-source).abs()<2e-9,"source constraint: {}",solver.name());
            assert!((values[1]-target).abs()<2e-9,"prescribed root: {}",solver.name());
            assert!((values[values.len()-1]+current).abs()<1e-11,"source current polarity");
            assert!(values[2..2+extra_nodes].iter().all(|v|v.abs()<1e-12));
            assert!(report.iterations<=50);
            assert!(report.residual_inf<1e-11);
        }
    }
}
#[test]
fn tiny_and_sparse_graphs_match_the_same_analytical_root_on_both_providers() {
    for extra in [0,40]{check(0.6,1000.,extra);}
}
proptest::proptest! {
    #![proptest_config(proptest::test_runner::Config {
        cases:32,failure_persistence:None,..Default::default()
    })]
    #[test]
    fn prescribed_forward_load_lines_keep_physical_bounds(
        target in 0.2_f64..0.65,resistance in 100_f64..10000.
    ) {check(target,resistance,0);}
}
