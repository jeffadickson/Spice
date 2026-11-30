use circuit_simulator::api::{Request,run};
fn request(v:f64,backend:&str,ac:bool)->serde_json::Value {
 serde_json::json!({"schema_version":"1","case_id":"junction-cap-probe","backend":backend,
 "circuit":{"nodes":["0","p","n"],"elements":[
 {"kind":"voltage","id":"VP","p":1,"n":0,"volts":v+0.7},
 {"kind":"voltage","id":"VN","p":2,"n":0,"volts":0.7},
 {"kind":"spice_diode","id":"D","p":1,"n":2,"model":{
 "saturation_amps":1e-14,"thermal_volts":0.02585,"junction_farads":2e-12,
 "junction_volts":0.8,"grading":0.5,"forward_coefficient":0.5,"transit_seconds":1e-9}}]},
 "analysis":if ac{serde_json::json!({"kind":"ac","frequencies_hz":[1000.,10000.]})}else{serde_json::json!({"kind":"operating_point"})},
 "experiment":{"measurements":[],"assertions":[],"observables":[{"kind":"junction_capacitance","id":"D","elements":["D"]}]}})
}
fn expected(v:f64)->f64 {
 let c=if v<0.4 {2e-12/(1.-v/0.8).sqrt()}else{2e-12/(0.5_f64.powf(1.5))*(0.25+0.5*v/0.8)};
 c+1e-9*1e-14/0.02585*(v/0.02585).exp()
}
#[test] fn requested_floating_capacitance_is_physical_self_derivative_on_both_cpu_providers(){
 for b in ["lu","faer"] {for v in [-0.2,0.,0.4_f64.next_down(),0.4,0.4_f64.next_up(),0.55] {
  let req:Request=serde_json::from_value(request(v,b,false)).unwrap();let result=run(&req).unwrap();
  let col=result.signals.iter().position(|s|s.id=="c_junction(D)").expect("requested capacitance signal");
  assert_eq!(result.signals[col].quantity,"capacitance");assert_eq!(result.signals[col].unit,"F");
  let actual=result.samples[0].values[col];let gold=expected(v);assert!((actual-gold).abs()<=1e-25+gold.abs()*1e-10,"{v} {actual} {gold}");
 }}
}
#[test] fn ac_capacitance_uses_dc_bias_and_is_not_a_voltage_phasor(){
 let req:Request=serde_json::from_value(request(0.2,"faer",true)).unwrap();let result=run(&req).unwrap();
 let col=result.signals.iter().position(|s|s.id=="c_junction(D)").unwrap();
 for row in result.ac_samples {assert!((row.values[col].real-expected(0.2)).abs()<1e-24);assert_eq!(row.values[col].imag,0.);}
}
#[test] fn missing_duplicate_and_unknown_capacitance_requests_refuse_before_publishing(){
 for names in [serde_json::json!([]),serde_json::json!(["missing"]),serde_json::json!(["D","D"]),serde_json::json!([""])] {
  let mut data=request(0.2,"lu",false);data["experiment"]["observables"][0]["elements"]=names;
  let parsed=serde_json::from_value::<Request>(data);assert!(parsed.is_err()||run(&parsed.unwrap()).is_err());
 }
 let mut data=request(0.2,"lu",false);
 let duplicate=data["experiment"]["observables"][0].clone();data["experiment"]["observables"].as_array_mut().unwrap().push(duplicate);
 assert!(run(&serde_json::from_value::<Request>(data).unwrap()).is_err());
}
#[test] fn absent_observation_preserves_existing_shape_and_wire_omission(){
 let mut data=request(0.2,"lu",false);data["experiment"].as_object_mut().unwrap().remove("observables");
 let req:Request=serde_json::from_value(data).unwrap();assert!(serde_json::to_value(&req).unwrap()["experiment"].get("observables").is_none());
 assert!(!run(&req).unwrap().signals.iter().any(|s|s.quantity=="capacitance"));
}

#[test] fn parallel_terms_sum_but_reversed_terminals_refuse(){
 let mut data=request(0.2,"faer",false);let mut second=data["circuit"]["elements"][2].clone();second["id"]=serde_json::json!("D2");
 data["circuit"]["elements"].as_array_mut().unwrap().push(second);
 data["experiment"]["observables"][0]["elements"]=serde_json::json!(["D","D2"]);
 let result=run(&serde_json::from_value::<Request>(data.clone()).unwrap()).unwrap();
 let col=result.signals.iter().position(|s|s.id=="c_junction(D)").unwrap();
 assert!((result.samples[0].values[col]-2.*expected(0.2)).abs()<1e-24);
 data["circuit"]["elements"][3]["p"]=serde_json::json!(2);data["circuit"]["elements"][3]["n"]=serde_json::json!(1);
 assert!(run(&serde_json::from_value::<Request>(data).unwrap()).is_err());
}
proptest::proptest! {
 #[test]
 fn randomized_capacitance_matches_independent_depletion_derivative(v in -2.0f64..0.55) {
  let req:Request=serde_json::from_value(request(v,"faer",false)).unwrap();
  let result=run(&req).unwrap();
  let col=result.signals.iter().position(|s|s.id=="c_junction(D)").unwrap();
  let gold=expected(v);
  proptest::prop_assert!((result.samples[0].values[col]-gold).abs()<=1e-25+gold.abs()*1e-10);
 }
}