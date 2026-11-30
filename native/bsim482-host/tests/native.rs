use spice_bsim482_host::{Error,Model,Parameter,Scope,Value};
fn parameters()->Vec<Parameter>{vec![Parameter{scope:Scope::Model,name:"version".into(),value:Value::Real(4.82)},Parameter{scope:Scope::Instance,name:"l".into(),value:Value::Real(1e-6)},Parameter{scope:Scope::Instance,name:"w".into(),value:Value::Real(1e-5)}]}
#[test]
#[ignore="requires trusted Windows BSIM4 provider and E: diagnostic root"]
fn complete_internal_topology_and_repeatable_current_jacobians() {
    let mut p=parameters();p.push(Parameter{scope:Scope::Model,name:"rgatemod".into(),value:Value::Integer(1)});
    let model=Model::new(1,&p,27.,1e-12).unwrap();assert_eq!(model.nodes(),["d","g","s","b","gate"]);
    let bias=[1.,1.1,0.,-0.1,0.9];let baseline=model.evaluate(&bias).unwrap();assert_eq!(baseline.currents.len(),5);assert_eq!(baseline.jacobian.len(),25);
    assert!(baseline.currents.iter().sum::<f64>().abs()<1e-12);
    for column in 0..5 {let mut a=bias;let mut b=bias;a[column]+=1e-5;b[column]-=1e-5;let plus=model.evaluate(&a).unwrap();let minus=model.evaluate(&b).unwrap();for row in 0..5{let expected=baseline.jacobian[row*5+column];let actual=(plus.currents[row]-minus.currents[row])/2e-5;assert!((expected-actual).abs()<=1e-10+1e-4*expected.abs(),"row{row}column{column}: {expected} != {actual}");}}
    assert!(matches!(model.evaluate(&[1.,1.,0.,0.]),Err(Error::InvalidInput(_))));
    assert!(matches!(model.evaluate(&[f64::NAN,1.,0.,0.,1.]),Err(Error::InvalidInput(_))));
    let again=model.evaluate(&bias).unwrap();assert_eq!(baseline.currents,again.currents);
}
#[test]
#[ignore="requires trusted Windows BSIM4 provider and E: diagnostic root"]
fn cloned_model_serializes_real_cross_thread_native_calls() {
    let model=Model::new(1,&parameters(),27.,1e-12).unwrap();let first=model.evaluate(&[1.,1.,0.,0.]).unwrap();
    let workers:Vec<_>=(0..4).map(|_|{let m=model.clone();std::thread::spawn(move||{for _ in 0..16{assert!(m.evaluate(&[1.,1.,0.,0.]).unwrap().currents[0]>0.);}})}).collect();
    for worker in workers{worker.join().unwrap();}assert_eq!(first.currents,model.evaluate(&[1.,1.,0.,0.]).unwrap().currents);
}
#[test]
#[ignore="requires trusted Windows BSIM4 provider and E: diagnostic root"]
fn native_model_refusals_are_structured_and_cleanup_is_repeatable() {
    for _ in 0..16 {let m=Model::new(-1,&parameters(),-55.,1e-12).unwrap();assert!(m.evaluate(&[-1.,-1.,0.,0.]).unwrap().currents[0]<0.);}
    let mut p=parameters();p.push(Parameter{scope:Scope::Model,name:"typo".into(),value:Value::Real(1.)});assert!(matches!(Model::new(1,&p,27.,1e-12),Err(Error::Native{code:4,..})));
}
#[test]
#[ignore="requires trusted Windows BSIM4 provider and E: diagnostic root"]
fn failed_native_trial_does_not_poison_clones_or_later_valid_biases() {
    let model=Model::new(1,&parameters(),27.,1e-12).unwrap();
    let baseline=model.evaluate(&[1.,1.,0.,0.]).unwrap();
    let clone=model.clone();
    // Finite inputs overflow an internal voltage difference or model equation.
    assert!(matches!(model.evaluate(&[1e200,1.,0.,0.]),Err(Error::Native{code:5,..})));
    assert_eq!(baseline.currents,clone.evaluate(&[1.,1.,0.,0.]).unwrap().currents);
    assert_eq!(baseline.currents,model.evaluate(&[1.,1.,0.,0.]).unwrap().currents);
}
#[test]
#[ignore="requires trusted BSIM4 provider and explicit lineage ABI"]
fn selected_kernel_lineage_is_explicit_not_inferred_from_card_version(){
    let model=Model::new(1,&parameters(),27.,1e-12).unwrap();
        let expected=match std::env::var("SPICE_BSIM482_EXPECTED_LINEAGE").as_deref(){
        Ok("berkeley482")=>spice_bsim482_host::Lineage::Berkeley482,
        Ok("ngspice47")=>spice_bsim482_host::Lineage::Ngspice47Bsim483,
        _=>panic!("set independent expected kernel lineage for this native gate"),
    };
    assert_eq!(model.lineage(),expected);
}
