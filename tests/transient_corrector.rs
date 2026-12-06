//! High-impedance transient roots prescribed independently of Newton stopping.
use circuit_simulator::{backend::DenseLu,backend_faer::FaerSparseLu,compile::compile,
    linalg::LinearSolver,netlist::parse,newton::{self,NewtonOptions}};

fn check(target:f64,resistance:f64) {
    let capacitance=1./resistance;
    let conduction=target/resistance+1e-30*(target/0.025).exp_m1();
    for trap in [false,true] {
        let current=conduction+(if trap {2.}else{1.})*capacitance*target;
        assert!(current<1e-12,"witness must be below the unchanged current tolerance");
        let deck=format!("* Prescribed weak RC root\nI1 0 x {current:.17e}\nR1 x 0 {resistance:.17e}\nC1 x 0 {capacitance:.17e}\nD1 x 0 1e-30 25m\n.end\n");
        let plan=compile(&parse(&deck).unwrap()).unwrap();
        for solver in [&DenseLu as &dyn LinearSolver,&FaerSparseLu] {
            let (values,report)=if trap {
                newton::solve_trapezoidal_step(&plan,solver,NewtonOptions::default(),&[0.],1.,plan.rhs(),&[0.])
            }else{newton::solve_backward_euler_step(&plan,solver,NewtonOptions::default(),&[0.],1.,plan.rhs())}.unwrap();
            assert!((values[0]-target).abs()<1e-9,"{} trap={trap}: {} versus {target}",solver.name(),values[0]);
            assert!(report.linear_solves>0,"a nonzero current residual cannot prove a small voltage correction");
        }
    }
}
#[test]
fn subthreshold_current_does_not_freeze_a_high_impedance_transient() {check(0.1,1e12);}
#[test]
fn exact_equilibrium_keeps_the_zero_solve_path_and_insufficient_work_fails_explicitly() {
    let steady=compile(&parse("* Equilibrium\nR1 x 0 1e12\nC1 x 0 1p\nD1 x 0 1e-30 25m\n.end\n").unwrap()).unwrap();
    for solver in [&DenseLu as &dyn LinearSolver,&FaerSparseLu] {
      for trap in [false,true] {
        let solve=|plan:&circuit_simulator::compile::CompiledCircuit,options:NewtonOptions| {
            if trap {newton::solve_trapezoidal_step(plan,solver,options,&[0.],1.,plan.rhs(),&[0.])}
            else {newton::solve_backward_euler_step(plan,solver,options,&[0.],1.,plan.rhs())}
        };
        let (values,report)=solve(&steady,NewtonOptions::default()).unwrap();
        assert_eq!(values,[0.]);assert_eq!(report.linear_solves,0);
        let driven=compile(&parse("* Bounded correction\nI1 0 x 0.3p\nR1 x 0 1e12\nC1 x 0 1p\nD1 x 0 1e-30 25m\n.end\n").unwrap()).unwrap();
        let error=solve(&driven,NewtonOptions{max_iterations:1,..Default::default()}).unwrap_err();
        assert_eq!(error.code,circuit_simulator::error::ErrorCode::NumericalFailure);
      }
    }
}
proptest::proptest! {
    #![proptest_config(proptest::test_runner::Config {cases:32,failure_persistence:None,..Default::default()})]
    #[test]
    fn weak_rc_roots_retain_both_dimensional_acceptance_tests(target in 0.01_f64..0.2,resistance in 1e12_f64..1e13) {
        check(target,resistance);
    }
}
