//! Node cardinality is independent of source/element budgets and physical circuit correctness.
use circuit_simulator::{circuit::{Circuit,Element},ids::NodeId as N,netlist,error::ErrorCode};
fn ladder(count:usize)->Circuit {
    let mut elements=vec![Element::Voltage{id:"V".into(),p:N(1),n:N(0),volts:1.}];
    for i in 1..count-1 {elements.push(Element::Resistor{id:format!("R{i}"),p:N(i),n:N(i+1),ohms:1000.});}
    elements.push(Element::Resistor{id:"RL".into(),p:N(count-1),n:N(0),ohms:1000.});
    Circuit{nodes:(0..count).map(|i|if i==0{"0".into()}else{format!("n{i}")}).collect(),elements}
}
#[test]
fn node_capacity_is_inclusive_at_1024_in_structured_and_text_paths(){
    for count in [129,256,511,512,1023,1024] {
        let c=ladder(count);assert!(c.validate().is_ok(),"count={count}");
        let mut text=String::from("title: bounded nodes\nV1 n1 0 1\n");
        for i in 1..count {text.push_str(&format!("R{i} n{i} 0 1k\n"));}
        assert_eq!(netlist::parse(&text).unwrap().nodes.len(),count);
    }
}
#[test]
fn a_1025th_node_refuses_without_conflating_element_capacity(){
    let c=ladder(1025);assert_eq!(c.validate().unwrap_err().code,ErrorCode::ResourceExhausted);
    let mut text=String::from("title: too many nodes\n");
    for i in 1..1025{text.push_str(&format!("R{i} n{i} 0 1k\n"));}
    assert_eq!(netlist::parse(&text).unwrap_err().code,ErrorCode::ResourceExhausted);
}

fn check_analytical_ladder(count:usize,backend:&str){
    use circuit_simulator::api::{run,Request,Analysis};
    let result=run(&Request{schema_version:"1".into(),case_id:format!("node-ladder-{count}"),circuit:ladder(count),analysis:Analysis::OperatingPoint,backend:backend.into(),experiment:None}).unwrap();
    assert!(result.complete);assert_eq!(result.samples.len(),1);
    for i in 1..count {
        let index=result.signals.iter().position(|s|s.id==format!("v(n{i})")).unwrap();
        let expected=(count-i) as f64/(count-1) as f64;
        assert!((result.samples[0].values[index]-expected).abs()<1e-9,"node={i}, count={count}, backend={backend}");
    }
}
#[test]
fn full_limit_ladder_runs_with_independent_physical_reference_on_both_cpu_providers(){
    for backend in ["lu","faer"] {check_analytical_ladder(1024,backend);}
}
proptest::proptest!{
    #![proptest_config(proptest::test_runner::Config{cases:16,rng_seed:proptest::test_runner::RngSeed::Fixed(2026120102),failure_persistence:None,..Default::default()})]
    #[test]
    fn changing_large_node_counts_preserve_resistor_division(count in 513_usize..=1024){check_analytical_ladder(count,"faer");}
}

#[test]
fn matrix_envelope_covers_node_plus_branch_unknowns_and_still_rejects_oversize(){
    use circuit_simulator::{linalg::{Matrix,LinearSolver},backend::{DenseLu,DenseQr},backend_faer::FaerSparseLu,sparse::CscMatrix};
    let n=1535;
    let a=CscMatrix::new(n,(0..=n).collect(),(0..n).collect(),vec![2.;n]).unwrap();
    let x=FaerSparseLu.solve_compiled_csc(&a,&vec![6.;n]).unwrap();
    assert!(x.iter().all(|v|(*v-3.).abs()<1e-12));
    assert!(Matrix::zeros(n).is_ok());assert!(Matrix::zeros(n+1).is_err());
    assert!(CscMatrix::new(n+1,(0..=n+1).collect(),(0..n+1).collect(),vec![2.;n+1]).is_err());
    for solver in [&DenseLu as &dyn LinearSolver,&DenseQr,&FaerSparseLu] {assert_eq!(solver.capabilities().max_unknowns,n);}
}
#[cfg(feature="intel-opencl")]
#[test]
fn intel_profile_stays_at_256_unknowns_and_refuses_before_native_dispatch(){
    use circuit_simulator::{linalg::{Matrix,LinearSolver},backend_intel::IntelOpenCl};
    let a=Matrix::zeros(257).unwrap();let rhs=vec![0.;257];
    assert_eq!(IntelOpenCl.capabilities().max_unknowns,256);
    assert_eq!(IntelOpenCl.solve(&a,&rhs).unwrap_err().code,ErrorCode::Unsupported);
    assert_eq!(IntelOpenCl.solve_complex(&a,&a,&rhs).unwrap_err().code,ErrorCode::Unsupported);
}

#[test]
fn complex_cpu_paths_beyond_256_preserve_phase_and_dimension(){
    use circuit_simulator::{linalg::{Matrix,LinearSolver},backend::DenseLu,backend_faer::FaerSparseLu,sparse::CscPattern,solver_contract::SparseComplexSystem};
    use num_complex::Complex64 as C;
    let n=1535;
    let pattern=CscPattern::new(n,(0..=n).collect(),(0..n).collect()).unwrap();
    let system=SparseComplexSystem::new(pattern,vec![C::new(2.,1.);n]).unwrap();
    let x=FaerSparseLu.solve_complex_csc(&system,&vec![C::new(4.,-3.);n]).unwrap();
    assert!(x.iter().all(|v|(*v-C::new(1.,-2.)).norm()<1e-12));
    let n=257;let mut re=Matrix::zeros(n).unwrap();let mut im=Matrix::zeros(n).unwrap();
    for i in 0..n {re.values[i*n+i]=2.;im.values[i*n+i]=1.;}
    let x=DenseLu.solve_complex_rhs(&re,&im,&vec![C::new(4.,-3.);n]).unwrap();
    assert!(x.iter().all(|v|(*v-C::new(1.,-2.)).norm()<1e-12));
}

#[test]
fn compiler_admits_exact_joint_node_and_branch_envelope_before_solver_rank_checks(){
    let mut c=ladder(512);
    // These parallel ideal constraints intentionally need not be full rank.
    // This is an allocation/index boundary test, not a claim that they converge.
    c.elements=(0..1024).map(|i|Element::Voltage{id:format!("V{i}"),p:N(i%511+1),n:N(0),volts:0.}).collect();
    let plan=circuit_simulator::compile::compile(&c).unwrap();
    assert_eq!(plan.unknown_count(),1535);assert_eq!(plan.rhs().len(),1535);
    assert_eq!(plan.conductance_sparse().dimension(),1535);
    assert_eq!(plan.charge_sparse().dimension(),1535);
}
