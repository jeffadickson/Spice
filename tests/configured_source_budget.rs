//! Exact source-override admission through the independent configured audit.
use circuit_simulator::{audit::{self,AuditOptions},backend::DenseLu,backend_faer::FaerSparseLu,
    circuit::{Circuit,Element},compile::compile,configured::{self,Method,TransientConfig},
    error::ErrorCode,ids::NodeId as N,sources::SourceOverride,transient::Sample,waveform::Waveform};

fn fixture(count:usize)->(Circuit,TransientConfig,Sample,Sample) {
    // One voltage source pins a two-unknown MNA system. Parallel zero-current
    // sources change only override cardinality, never conditioning or node count.
    let mut elements=vec![Element::Voltage{id:"V1".into(),p:N(1),n:N(0),volts:0.75}];
    let mut sources=Vec::new();
    if count>0 {sources.push(SourceOverride{id:"V1".into(),waveform:Waveform::Constant{value:0.75}});}
    for index in 1..count {
        let id=format!("I{index}");
        elements.push(Element::Current{id:id.clone(),p:N(1),n:N(0),amps:0.});
        sources.push(SourceOverride{id,waveform:Waveform::Constant{value:0.}});
    }
    let circuit=Circuit{nodes:vec!["0".into(),"out".into()],elements};
    let config=TransientConfig{stop_s:0.25,max_step_s:0.25,method:Method::Trapezoidal,sources,..Default::default()};
    let before=Sample{time_s:0.,values:vec![0.75,0.]};
    let after=Sample{time_s:0.25,values:vec![0.75,0.]};
    (circuit,config,before,after)
}

#[test]
fn all_128_overrides_are_admitted_and_execute_on_both_cpu_providers() {
    for count in [0,1,127,128] {
        let (circuit,config,before,after)=fixture(count);
        let report=audit::configured_step(&circuit,&before,&after,&config,AuditOptions::default()).unwrap();
        assert!(!report.has_failures());
        assert!(report.checks.iter().all(|c|c.discrepancy.is_some()&&c.tolerance.is_some()));
    }
    let (circuit,config,_,_)=fixture(128);
    let plan=compile(&circuit).unwrap();
    for solver in [&DenseLu as &dyn circuit_simulator::linalg::LinearSolver,&FaerSparseLu] {
        let result=configured::run(&plan,solver,&config,&false.into()).unwrap();
        assert!(result.samples.len()>=2);
        for state in &result.samples {assert_eq!(state.values,vec![0.75,0.]);}
        for pair in result.samples.windows(2) {
            assert!(!audit::configured_step(&circuit,&pair[0],&pair[1],&config,AuditOptions::default()).unwrap().has_failures());
        }
    }
}

#[test]
fn every_oversized_count_refuses_and_the_original_inputs_remain_reusable() {
    for count in [129,130,256] {
        let (circuit,mut config,before,after)=fixture(count);
        let failure=audit::configured_step(&circuit,&before,&after,&config,AuditOptions::default()).unwrap_err();
        assert_eq!(failure.code,ErrorCode::InvalidInput);
        assert_eq!(config.sources.len(),count);
        // Remove only the excess override descriptors; the extra physical
        // zero-current sources remain in the same valid circuit.
        config.sources.truncate(128);
        assert!(!audit::configured_step(&circuit,&before,&after,&config,AuditOptions::default()).unwrap().has_failures());
    }
}

#[test]
fn seeded_counts_straddle_the_exact_inclusive_boundary() {
    use proptest::{prelude::*,test_runner::{Config,RngSeed,TestRunner}};
    let runner=Config{cases:64,rng_seed:RngSeed::Fixed(2026112906),failure_persistence:None,..Config::default()};
    TestRunner::new(runner).run(&(0_usize..129,129_usize..257),|(accepted,rejected)| {
        for (count,wanted) in [(accepted,true),(rejected,false)] {
            let (circuit,config,before,after)=fixture(count);
            let actual=audit::configured_step(&circuit,&before,&after,&config,AuditOptions::default());
            prop_assert_eq!(actual.as_ref().is_ok_and(|report| !report.has_failures()),wanted);
        }
        Ok(())
    }).unwrap();
}
