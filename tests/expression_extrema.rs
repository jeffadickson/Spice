//! Native extrema preserve ngspice's operand-order conventions, finite domains and wire transport.
use circuit_simulator::expression::Expr as E;
fn input()->Box<E>{Box::new(E::Input)}
fn zero()->Box<E>{Box::new(E::Constant(0.))}
#[test]
fn extrema_values_slopes_and_ties_are_explicit(){
    let min:E=serde_json::from_str(r#"{"op":"min","left":{"op":"input"},"right":{"op":"constant","value":0}}"#).unwrap();
    let max:E=serde_json::from_str(r#"{"op":"max","left":{"op":"constant","value":0},"right":{"op":"input"}}"#).unwrap();
    for (x,mn,mx,dmn,dmx) in [(-2.,-2.,0.,1.,0.),(0.,0.,0.,0.,1.),(2.,0.,2.,0.,1.)]{
        assert_eq!(min.evaluate(x).unwrap(),(mn,dmn));assert_eq!(max.evaluate(x).unwrap(),(mx,dmx));
    }
    assert_eq!(E::Min(zero(),input()).evaluate(0.).unwrap().1,1.);
    assert_eq!(E::Max(input(),zero()).evaluate(0.).unwrap().1,0.);
    assert_eq!(E::Min(input(),zero()).evaluate(-0.).unwrap().0.to_bits(),(-0_f64).to_bits());
    assert_eq!(E::Max(input(),Box::new(E::Constant(-0.))).evaluate(0.).unwrap().0.to_bits(),(-0_f64).to_bits());
    // Direct selection avoids overflowing a-b or the common abs-based identity.
    assert_eq!(E::Max(input(),Box::new(E::Constant(-f64::MAX))).evaluate(f64::MAX).unwrap(),(f64::MAX,1.));
    for e in [min,max]{e.validate().unwrap();let json=serde_json::to_string(&e).unwrap();let round:E=serde_json::from_str(&json).unwrap();assert_eq!(round.evaluate(2.).unwrap(),e.evaluate(2.).unwrap());}
}
#[test]
fn extrema_do_not_mask_an_invalid_operand(){
    let invalid=Box::new(E::Log(Box::new(E::Constant(-1.))));
    assert!(E::Max(Box::new(E::Constant(100.)),invalid.clone()).evaluate(0.).is_err());
    assert!(E::Min(invalid,Box::new(E::Constant(-100.))).evaluate(0.).is_err());
    assert!(E::Min(input(),Box::new(E::Constant(f64::NAN))).validate().is_err());
    for expression in [E::Min(input(),zero()),E::Max(input(),zero())]{
        assert!(circuit_simulator::waveform::Waveform::TimeExpression{expression}.validate().is_err());
    }
    for bad in [r#"{"op":"min","left":{"op":"input"}}"#,r#"{"op":"max","left":{"op":"input"},"right":{"op":"input"},"extra":0}"#]{
        assert!(serde_json::from_str::<E>(bad).is_err());
    }
}
#[test]
fn public_cpu_solver_and_independent_constraint_audit_retain_extrema(){
    use circuit_simulator::api::{Request,run};
    use circuit_simulator::audit::{dc,AuditOptions,CheckStatus};
    for backend in ["lu","faer"]{for op in ["min","max"]{for x in [-2_f64,0.,2.]{
        let request:Request=serde_json::from_value(serde_json::json!({
            "schema_version":"1","case_id":"extrema","backend":backend,
            "circuit":{"nodes":["0","in","out"],"elements":[
                {"kind":"voltage","id":"V1","p":1,"n":0,"volts":x},
                {"kind":"behavioral_voltage","id":"B1","p":2,"n":0,"cp":1,"cn":0,
                 "expression":{"op":op,"left":{"op":"input"},"right":{"op":"constant","value":0.}}},
                {"kind":"resistor","id":"R1","p":2,"n":0,"ohms":1000.}
            ]},"analysis":{"kind":"operating_point"}})).unwrap();
        let mut response=run(&request).unwrap();assert!(response.complete);
        let col=response.signals.iter().position(|s|s.id=="v(out)").unwrap();
        let expected=if op=="min"{x.min(0.)}else{x.max(0.)};
        assert!((response.samples[0].values[col]-expected).abs()<1e-10);
        response.samples[0].values[col]+=0.1;
        let audit=dc(&request.circuit,&response.samples[0].values,AuditOptions::default(),None).unwrap();
        assert!(audit.checks.iter().any(|check|check.id=="constraint:B1"&&check.status==CheckStatus::Failed));
    }}}
}
proptest::proptest!{
    #![proptest_config(proptest::test_runner::Config{cases:32,rng_seed:proptest::test_runner::RngSeed::Fixed(2026120105),failure_persistence:None,..Default::default()})]
    #[test]
    fn extrema_match_order_and_finite_difference_away_from_corners(x in -1000f64..1000f64,c in -1000f64..1000f64){
        proptest::prop_assume!((x-c).abs()>0.01);
        for (e,expected) in [(E::Min(input(),Box::new(E::Constant(c))),x.min(c)),(E::Max(input(),Box::new(E::Constant(c))),x.max(c))]{
            let (value,slope)=e.evaluate(x).unwrap();proptest::prop_assert_eq!(value,expected);
            let h=1e-4;let fd=(e.evaluate(x+h).unwrap().0-e.evaluate(x-h).unwrap().0)/(2.*h);
            proptest::prop_assert!((slope-fd).abs()<1e-7);
        }
    }
}
