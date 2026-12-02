use circuit_simulator::{api,error::ErrorCode};
fn request()->api::Request{
 let internal=["collector","base","emitter","substrate","collCI","baseBP","baseBI","xf1","xf2"];
 let mut names=vec!["0","c","b"];names.extend(internal);
 serde_json::from_value(serde_json::json!({"schema_version":"1","case_id":"vbic-full-node","backend":"faer","circuit":{"nodes":names,"elements":[{"kind":"voltage","id":"vc","p":1,"n":0,"volts":1.0},{"kind":"voltage","id":"vb","p":2,"n":0,"volts":0.65},{"kind":"vbic","id":"q","p":1,"n":0,"base":2,"substrate":0,"internal_nodes":[3,4,5,6,7,8,9,10,11],"model":{"polarity":1,"temperature_celsius":27.0,"gmin_siemens":1e-12,"model_parameters":{"is":1e-16,"rcx":10.,"rci":60.,"rbx":10.,"rbi":40.,"re":2.,"rs":20.,"rbp":40.,"td":2e-11},"instance_parameters":{},"internal_node_names":internal}}]},"analysis":{"kind":"operating_point"}})).unwrap()
}
#[test]
#[ignore="requires trusted VBIC native module"]
fn full_node_dc_runs_newton_and_physical_audits(){
 let result=api::run(&request()).unwrap();assert!(!result.consistency.has_failures());
 assert!(result.diagnostics.iter().any(|d|d.code=="device_model_lineage"&&d.message.contains("VBIC")));
 assert!((result.samples[0].values[0]-1.).abs()<1e-9);
 assert_eq!(result.signals.iter().filter(|s|s.quantity=="model_state"&&s.unit=="1"&&s.id.starts_with("state(")).count(),2);
 let states:Vec<_>=result.consistency.checks.iter().filter(|c|c.id.starts_with("device_state:")).collect();
 assert_eq!(states.len(),2);for name in ["device_state:xf1","device_state:xf2"]{assert!(states.iter().any(|c|c.id==name&&c.unit=="1"&&c.status==circuit_simulator::audit::CheckStatus::Passed));}
}
#[test]fn invalid_private_node_binding_is_rejected_without_loading_provider(){
 let mut r=request();if let circuit_simulator::circuit::Element::Vbic{internal_nodes,..}=&mut r.circuit.elements[2]{internal_nodes[0]=circuit_simulator::ids::NodeId(1);}
 assert_eq!(r.circuit.validate().unwrap_err().code,ErrorCode::InvalidInput);
}
#[test]
#[ignore="requires explicitly selected legacy ABI1-only VBIC module; QC modules admit AC"]
fn legacy_dc_module_dynamic_analysis_refuses_instead_of_substituting_zero_charge(){
 let mut r=request();for analysis in [api::Analysis::Ac{frequencies_hz:vec![1.],source_phasors:vec![]},api::Analysis::Transient{options:circuit_simulator::transient::TransientOptions{stop_s:1e-3,step_s:1e-4,max_steps:20}},api::Analysis::TransientConfigured{options:circuit_simulator::configured::TransientConfig{stop_s:1e-3,max_step_s:1e-4,max_steps:20,..Default::default()}}]{r.analysis=analysis;assert_eq!(api::run(&r).unwrap_err().code,ErrorCode::Unsupported);}
}

#[test]fn private_coordinates_cannot_be_attached_as_external_controls(){
 let mut r=request();r.circuit.elements.push(circuit_simulator::circuit::Element::Vccs{id:"bad-control".into(),p:circuit_simulator::ids::NodeId(1),n:circuit_simulator::ids::NodeId(0),cp:circuit_simulator::ids::NodeId(10),cn:circuit_simulator::ids::NodeId(0),siemens:1.});
 assert_eq!(r.circuit.validate().unwrap_err().code,ErrorCode::InvalidInput);
}
#[test]
#[ignore="requires trusted VBIC native module"]
fn seeded_biases_agree_on_lu_and_faer_with_separate_auxiliary_coordinates(){
 use proptest::{prelude::*,test_runner::{Config,RngSeed,TestRunner}};
 let mut runner=TestRunner::new(Config{cases:16,rng_seed:RngSeed::Fixed(2026120201),failure_persistence:None,..Default::default()});
 runner.run(&(0.1f64..1.5,0.1f64..0.65),|(c,b)|{
   let mut r=request();if let circuit_simulator::circuit::Element::Voltage{volts,..}=&mut r.circuit.elements[0]{*volts=c;}if let circuit_simulator::circuit::Element::Voltage{volts,..}=&mut r.circuit.elements[1]{*volts=b;}
   let faer=api::run(&r).unwrap();r.backend="lu".into();let lu=api::run(&r).unwrap();
   prop_assert!(!faer.consistency.has_failures()&&!lu.consistency.has_failures());
   for (a,b) in faer.samples[0].values.iter().zip(&lu.samples[0].values){prop_assert!((a-b).abs()<1e-9+1e-8*a.abs());}
   Ok(())
 }).unwrap();
}
#[cfg(feature="intel-opencl")]
#[test]
#[ignore="requires actual Intel and trusted VBIC modules"]
fn full_node_dc_agrees_on_actual_intel_without_fallback(){
 let mut r=request();let cpu=api::run(&r).unwrap();r.backend="intel".into();let gpu=api::run(&r).unwrap();
 assert!(!gpu.consistency.has_failures());
 for(a,b)in cpu.samples[0].values.iter().zip(&gpu.samples[0].values){assert!((a-b).abs()<=1e-9+1e-8*a.abs());}
 spice_intel_host::shutdown().unwrap();
}