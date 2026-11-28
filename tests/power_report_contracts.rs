//! Standalone power-report contracts, independent of solving an operating point.
//! Constructed finite bias vectors test passive signs, control polarity and
//! accumulation; they do not constitute deck or nonlinear convergence coverage.
use circuit_simulator::{circuit::Circuit,compile::{compile,CompiledCircuit},power::dc_power};
use serde_json::json;

fn fixture(scale:f64, common:f64)->(CompiledCircuit,Vec<f64>) {
    let circuit:Circuit=serde_json::from_value(json!({"nodes":["0","a","b","cp","cn"],"elements":[
        {"kind":"resistor","id":"R","p":1,"n":2,"ohms":5.},
        {"kind":"current","id":"I","p":1,"n":2,"amps":2.*scale},
        {"kind":"vccs","id":"G","p":1,"n":2,"cp":3,"cn":4,"siemens":2.},
        {"kind":"voltage","id":"V","p":1,"n":2,"volts":5.*scale},
        {"kind":"voltage","id":"VC","p":3,"n":4,"volts":-3.*scale}
    ]})).unwrap();
    let plan=compile(&circuit).unwrap();let mut x=vec![0.;plan.unknown_count()];
    x[..4].copy_from_slice(&[7.*scale+common,2.*scale+common,scale+common,4.*scale+common]);
    x[plan.branch_index("V").unwrap()]=3.*scale;
    (plan,x)
}

#[test]
fn absorbed_signed_and_absolute_power_follow_independent_element_laws() {
    let (plan,x)=fixture(1.,0.);let report=dc_power(&plan,&x).unwrap();
    for (name,expected) in [("R",5.),("I",10.),("G",-30.),("V",15.),("VC",0.)] {
        let actual=report.devices.iter().find(|d|d.id==name).unwrap().absorbed_w;
        assert_eq!(actual,expected,"device {name}");
    }
    assert_eq!(report.devices.len(),5);assert_eq!(report.sum_absorbed_w,0.);
    assert_eq!(report.sum_absolute_w,60.);
    // Reporting must retain an inconsistent vector's actual nonzero total;
    // conservation is an independent audit, never an assumed zero result.
    let mut inconsistent=x;inconsistent[plan.branch_index("V").unwrap()]=4.;
    let report=dc_power(&plan,&inconsistent).unwrap();
    assert_eq!(report.sum_absorbed_w,5.);assert_eq!(report.sum_absolute_w,65.);
}

#[test]
fn malformed_shapes_and_nonfinite_bias_return_errors_without_panics() {
    let (plan,x)=fixture(1.,0.);
    for len in 0..=x.len()+2 {
        if len!=x.len(){assert!(dc_power(&plan,&vec![0.;len]).is_err(),"length {len}");}
    }
    for index in 0..x.len(){for bad in [f64::NAN,f64::INFINITY,f64::NEG_INFINITY]{
        let mut broken=x.clone();broken[index]=bad;assert!(dc_power(&plan,&broken).is_err());
    }}
}

#[test]
fn absolute_accumulation_overflow_is_not_hidden_by_signed_cancellation() {
    // Each device's finite V*I is representable; their signed sum is zero,
    // but the absolute sum is not representable and must be refused.
    let circuit:Circuit=serde_json::from_value(json!({"nodes":["0","a"],"elements":[
        {"kind":"current","id":"IP","p":1,"n":0,"amps":f64::MAX},
        {"kind":"current","id":"IN","p":1,"n":0,"amps":-f64::MAX},
        {"kind":"voltage","id":"V","p":1,"n":0,"volts":1.}
    ]})).unwrap();let plan=compile(&circuit).unwrap();
    assert!(dc_power(&plan,&[1.,0.]).is_err());
}

#[test]
fn controlled_device_power_uses_differential_control_and_total_branch_current() {
    use circuit_simulator::expression::Expr;
    let resistance=serde_json::to_value(Expr::Add(Box::new(Expr::Constant(10.)),Box::new(Expr::Input))).unwrap();
    for (element,expected) in [
        (json!({"kind":"pspice_switch","id":"DUT","p":1,"n":2,"cp":3,"cn":4,"ron":5.,"roff":10.,"von":2.,"voff":1.}),[2.5,2.5]),
        (json!({"kind":"behavioral_resistor","id":"DUT","p":1,"n":2,"cp":3,"cn":4,"expression":resistance}),[25./7.,25./11.]),
        (json!({"kind":"voltage_scaled_cccs","id":"DUT","p":1,"n":2,"cp":3,"cn":4,"control_id":"VC","gain":2.,"voltage_coefficient":0.4,"factor_offset":0.3}),[-4.5,3.5])
    ] {
        let (plan,mut x)=fixture(1.,0.);let mut wire=serde_json::to_value(plan.circuit()).unwrap();
        wire["elements"].as_array_mut().unwrap().push(element);
        let circuit:Circuit=serde_json::from_value(wire).unwrap();let plan=compile(&circuit).unwrap();
        x[plan.branch_index("VC").unwrap()]=0.5;
        for (index,(cp,cn)) in [(1.,4.),(2.,1.)].into_iter().enumerate() {
            x[2]=cp;x[3]=cn;
            let report=dc_power(&plan,&x).unwrap();let actual=report.devices.iter().find(|d|d.id=="DUT").unwrap().absorbed_w;
            assert!((actual-expected[index]).abs()<1e-12,"{actual} versus {}",expected[index]);
        }
    }
}

proptest::proptest! {
    #![proptest_config(proptest::test_runner::Config{cases:64,
        rng_seed:proptest::test_runner::RngSeed::Fixed(2026112801),..Default::default()})]
    #[test]
    fn common_mode_translation_and_quadratic_scaling_preserve_power(scale in 1_i32..50, common in -100_i32..100) {
        let (plan,x)=fixture(f64::from(scale),f64::from(common));let report=dc_power(&plan,&x).unwrap();
        proptest::prop_assert_eq!(report.sum_absorbed_w,0.);
        proptest::prop_assert_eq!(report.sum_absolute_w,60.*f64::from(scale).powi(2));
    }
}
