use circuit_simulator::{api::{Request,run},spice_diode::SpiceDiodeModel};

fn model_json()->serde_json::Value {
 serde_json::json!({"saturation_amps":1e-12,"thermal_volts":0.025,
 "junction_farads":1e-12,"junction_volts":1.,"grading":0.5,"forward_coefficient":0.5,"transit_seconds":0.,
 "breakdown":{"knee_volts":10.,"thermal_volts":0.01}})
}

#[test]
fn reverse_avalanche_current_and_jacobian_have_the_declared_polarity(){
 let model:SpiceDiodeModel=serde_json::from_value(model_json()).unwrap();
 for v in [-10.001,-10.02,-10.1] {
  let actual=model.linearize(v).unwrap();let gold=-1e-12_f64*((-10.-v)/0.01_f64).exp();
  assert!((actual.current_amps-gold).abs()<gold.abs()*1e-12);
  assert!((actual.conductance_siemens+gold/0.01).abs()<gold.abs()*1e-10);
  let h=1e-6;let difference=(model.linearize(v+h).unwrap().current_amps-model.linearize(v-h).unwrap().current_amps)/(2.*h);
  assert!((difference-actual.conductance_siemens).abs()<actual.conductance_siemens*1e-7);
 }
 assert!(model.linearize(0.1).unwrap().current_amps>0.);
}

#[test]
fn unqualified_breakdown_domains_and_transport_refuse(){
 for (field,value) in [("knee_volts",0.),("knee_volts",-1.),("thermal_volts",0.),("thermal_volts",-0.1)] {
  let mut data=model_json();data["breakdown"][field]=serde_json::json!(value);
  assert!(match serde_json::from_value::<SpiceDiodeModel>(data){Err(_)=>true,Ok(m)=>m.validate().is_err()});
 }
 let mut data=model_json();data["transit_seconds"]=serde_json::json!(1e-9);
 assert!(match serde_json::from_value::<SpiceDiodeModel>(data){Err(_)=>true,Ok(m)=>m.validate().is_err()});
}

#[test]
fn series_limited_reverse_bias_converges_without_an_overflowing_trial(){
 let request=serde_json::json!({"schema_version":"1","case_id":"avalanche-series","backend":"faer",
  "circuit":{"nodes":["0","drive","junction"],"elements":[
   {"kind":"voltage","id":"V","p":1,"n":0,"volts":-25.},
   {"kind":"resistor","id":"R","p":1,"n":2,"ohms":1.},
   {"kind":"spice_diode","id":"D","p":2,"n":0,"model":model_json()}]},
  "analysis":{"kind":"operating_point"}});
 let result=run(&serde_json::from_value::<Request>(request).unwrap()).unwrap();
 let junction=result.samples[0].values[1];
 assert!(junction< -10.&&junction> -10.5);
 assert!(result.newton.unwrap().residual_inf<1e-8);
}

#[test]
fn missing_breakdown_keeps_the_legacy_wire_shape(){
 let mut data=model_json();data.as_object_mut().unwrap().remove("breakdown");
 let model:SpiceDiodeModel=serde_json::from_value(data).unwrap();
 assert!(serde_json::to_value(model).unwrap().get("breakdown").is_none());
 assert!((model.linearize(-15.).unwrap().current_amps+1e-12).abs()<1e-25);
}

proptest::proptest! {
 #[test]
 fn reverse_current_increases_in_magnitude_with_positive_incremental_conductance(overdrive in 0.001_f64..0.15) {
  let model:SpiceDiodeModel=serde_json::from_value(model_json()).unwrap();
  let v=-10.-overdrive;let x=model.linearize(v).unwrap();
  let h=1e-6;let gradient=(model.linearize(v+h).unwrap().current_amps-model.linearize(v-h).unwrap().current_amps)/(2.*h);
  proptest::prop_assert!(x.current_amps<0.&&x.conductance_siemens>0.);
  proptest::prop_assert!((gradient-x.conductance_siemens).abs()<=x.conductance_siemens*1e-7);
 }
}

#[test]
fn small_reverse_emission_does_not_cap_the_forward_exponential_domain(){
 let mut model=model_json();model["breakdown"]["thermal_volts"]=serde_json::json!(0.00025);
 let request=serde_json::json!({"schema_version":"1","case_id":"forward-small-nbv","backend":"faer",
 "circuit":{"nodes":["0","drive","junction"],"elements":[
 {"kind":"voltage","id":"V","p":1,"n":0,"volts":1.},
 {"kind":"resistor","id":"R","p":1,"n":2,"ohms":1000.},
 {"kind":"spice_diode","id":"D","p":2,"n":0,"model":model}]},
 "analysis":{"kind":"operating_point"}});
 let result=run(&serde_json::from_value::<Request>(request).unwrap()).unwrap();
 let junction=result.samples[0].values[1];assert!(junction>0.45&&junction<0.6);
 assert!(result.newton.unwrap().residual_inf<1e-8);
}

#[test]
fn avalanche_current_scale_does_not_scale_forward_current(){
 let mut data=model_json();data["breakdown"]["current_scale"]=serde_json::json!(0.5);
 let scaled:SpiceDiodeModel=serde_json::from_value(data.clone()).unwrap();
 let base:SpiceDiodeModel=serde_json::from_value(model_json()).unwrap();
 assert_eq!(scaled.linearize(0.1).unwrap().current_amps,base.linearize(0.1).unwrap().current_amps);
 let x=scaled.linearize(-10.02).unwrap();let y=base.linearize(-10.02).unwrap();
 assert_eq!(x.current_amps,y.current_amps*0.5);assert_eq!(x.conductance_siemens,y.conductance_siemens*0.5);
 for scale in [0.,-1.,1.1]{data["breakdown"]["current_scale"]=serde_json::json!(scale);let model:SpiceDiodeModel=serde_json::from_value(data.clone()).unwrap();assert!(model.validate().is_err());}
}

#[test]
fn avalanche_profile_preserves_the_prebreakdown_reverse_cubic(){
 let model:SpiceDiodeModel=serde_json::from_value(model_json()).unwrap();
 for v in [-0.1,-0.5,-5.] {
  let a=3.*0.025/(v*std::f64::consts::E);let cube=a*a*a;
  let gold=-1e-12*(1.+cube);let conductance=1e-12*3.*cube/v;
  let actual=model.linearize(v).unwrap();
  assert!((actual.current_amps-gold).abs()<1e-28);
  assert!((actual.conductance_siemens-conductance).abs()<conductance*1e-12);
 }
}
