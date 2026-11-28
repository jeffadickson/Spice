//! Public finite-bias assembly contracts; no operating-point convergence claim.
use circuit_simulator::{compile::{compile,CompiledCircuit},error::{ErrorCode,SimResult},
    netlist::parse,newton::{charge_at_bias_csc,conductance_at_bias_csc,linearize_with_rhs},sparse::CscMatrix};

fn plan()->CompiledCircuit {
    compile(&parse("title: Bias matrices\nR1 a 0 4\nR2 b 0 2\nC1 a b 2u\n.end\n").unwrap()).unwrap()
}
fn cells(matrix:&CscMatrix)->[[f64;2];2] {
    assert_eq!(matrix.dimension(),2);let mut out=[[0.;2];2];
    for(row,column,value)in matrix.entries(){out[row][column]+=value;}out
}
fn rejected<T>(result:SimResult<T>) {
    assert_eq!(result.err().expect("invalid bias/RHS accepted").code,ErrorCode::InvalidInput);
}
fn bad_vectors()->Vec<Vec<f64>> {
    let mut inputs=vec![vec![],vec![0.],vec![0.;3]];
    for index in 0..2 {for bad in [f64::NAN,f64::INFINITY,f64::NEG_INFINITY] {
        let mut x=vec![0.;2];x[index]=bad;inputs.push(x);
    }}inputs
}

#[test]
fn linear_charge_and_conductance_match_independent_element_derivatives() {
    let p=plan();let bias=[3.,1.];
    assert_eq!(cells(&conductance_at_bias_csc(&p,&bias).unwrap()),[[0.25,0.],[0.,0.5]]);
    assert_eq!(cells(&charge_at_bias_csc(&p,&bias).unwrap()),[[2e-6,-2e-6],[-2e-6,2e-6]]);
    let linear=linearize_with_rhs(&p,&bias,&[0.25,-0.75]).unwrap();
    assert_eq!(linear.residual,[0.5,1.25]);
    assert_eq!(linear.jacobian.n,2);
    assert_eq!(linear.jacobian.values,vec![0.25,0.,0.,0.5]);
}

#[test]
fn public_bias_adapters_reject_bad_shapes_and_nonfinite_states_without_panics() {
    let p=plan();for input in bad_vectors(){
        rejected(charge_at_bias_csc(&p,&input));
        rejected(conductance_at_bias_csc(&p,&input));
        rejected(linearize_with_rhs(&p,&input,&[0.,0.]));
    }
    // Failed boundary calls must not mutate the immutable plan.
    assert_eq!(cells(&charge_at_bias_csc(&p,&[3.,1.]).unwrap()),[[2e-6,-2e-6],[-2e-6,2e-6]]);
}

#[test]
fn a_valid_bias_does_not_make_a_malformed_source_rhs_acceptable() {
    let p=plan();for rhs in bad_vectors(){rejected(linearize_with_rhs(&p,&[3.,1.],&rhs));}
    assert_eq!(linearize_with_rhs(&p,&[3.,1.],&[0.25,-0.75]).unwrap().residual,[0.5,1.25]);
}

proptest::proptest! {
    #![proptest_config(proptest::test_runner::Config{cases:64,
        rng_seed:proptest::test_runner::RngSeed::Fixed(2026112802),..Default::default()})]
    #[test]
    fn dyadic_biases_preserve_static_derivatives_and_source_residuals(a in -100_i32..100,b in -100_i32..100,
        source_a in -100_i32..100,source_b in -100_i32..100) {
        let p=plan();let x=[f64::from(a)/4.,f64::from(b)/4.];let rhs=[f64::from(source_a)/4.,f64::from(source_b)/4.];
        proptest::prop_assert_eq!(cells(&conductance_at_bias_csc(&p,&x).unwrap()),[[0.25,0.],[0.,0.5]]);
        proptest::prop_assert_eq!(cells(&charge_at_bias_csc(&p,&x).unwrap()),[[2e-6,-2e-6],[-2e-6,2e-6]]);
        proptest::prop_assert_eq!(linearize_with_rhs(&p,&x,&rhs).unwrap().residual,vec![0.25*x[0]-rhs[0],0.5*x[1]-rhs[1]]);
    }
}
