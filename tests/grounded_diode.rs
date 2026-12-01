//! Ground-tied SPICE junctions retain laws/observables while contributing no circuit row.
use circuit_simulator::{api::{run,Request,Analysis},circuit::{Circuit,Element},ids::NodeId as N,
    spice_diode::SpiceDiodeModel,configured::{TransientConfig,Method},sources::SourceOverride,waveform::{Waveform,Point}};
fn model()->SpiceDiodeModel {SpiceDiodeModel{breakdown:None,saturation_amps:1e-14,thermal_volts:0.02585,junction_farads:2e-12,junction_volts:0.8,grading:0.5,forward_coefficient:0.5,transit_seconds:1e-9}}
fn circuit(junction:bool)->Circuit {
    let mut c=Circuit{nodes:vec!["0".into(),"in".into(),"out".into()],elements:vec![
        Element::Voltage{id:"V1".into(),p:N(1),n:N(0),volts:1.},
        Element::Resistor{id:"R1".into(),p:N(1),n:N(2),ohms:1000.},
        Element::Capacitor{id:"C1".into(),p:N(2),n:N(0),farads:1e-6}]};
    if junction {c.elements.push(Element::SpiceDiode{id:"D0".into(),p:N(0),n:N(0),model:model()});}c
}
fn request(backend:&str,analysis:Analysis,junction:bool)->Request {Request{schema_version:"1".into(),case_id:"grounded-diode".into(),circuit:circuit(junction),analysis,backend:backend.into(),experiment:None}}
#[test]
fn ground_profile_validates_law_but_other_self_connections_remain_refused(){
    assert!(circuit(true).validate().is_ok());
    let mut c=circuit(true);if let Element::SpiceDiode{model,..}=&mut c.elements[3]{model.thermal_volts=-1.;}assert!(c.validate().is_err());
    let mut c=circuit(true);if let Element::SpiceDiode{p,n,..}=&mut c.elements[3]{*p=N(2);*n=N(2);}assert!(c.validate().is_err());
    let mut c=circuit(false);c.elements.push(Element::Voltage{id:"bad".into(),p:N(0),n:N(0),volts:1.});assert!(c.validate().is_err());
    c.elements[3]=Element::Resistor{id:"bad".into(),p:N(0),n:N(0),ohms:1.};assert!(c.validate().is_err());
}
fn compare(backend:&str,analysis:Analysis){
    let mut a=request(backend,analysis.clone(),false);let mut b=request(backend,analysis.clone(),true);
    if matches!(analysis,Analysis::TransientConfigured{..}) {for r in [&mut a,&mut b]{if let Element::Voltage{volts,..}=&mut r.circuit.elements[0]{*volts=0.;}}}
    let baseline=run(&a).unwrap();let actual=run(&b).unwrap();assert!(actual.complete);
    assert_eq!(actual.samples.len(),baseline.samples.len());assert_eq!(actual.ac_samples.len(),baseline.ac_samples.len());
    for (i,signal) in baseline.signals.iter().enumerate(){
        let j=actual.signals.iter().position(|s|s.id==signal.id).unwrap();
        for (x,y) in baseline.samples.iter().zip(&actual.samples){assert!((x.time_s-y.time_s).abs()<1e-14);assert!((x.values[i]-y.values[j]).abs()<1e-10,"{backend}, {analysis:?}, signal={}, t={}, base={}, junction={}",signal.id,x.time_s,x.values[i],y.values[j]);}
        for (x,y) in baseline.ac_samples.iter().zip(&actual.ac_samples){assert!((x.values[i].real-y.values[j].real).abs()<1e-10);assert!((x.values[i].imag-y.values[j].imag).abs()<1e-10);}
    }
    let index=actual.signals.iter().position(|s|s.id=="i_conduction(D0)").expect("validated junction observation retained");
    for sample in &actual.samples{assert_eq!(sample.values[index],0.);}
    for sample in &actual.ac_samples{assert_eq!(sample.values[index].real,0.);assert_eq!(sample.values[index].imag,0.);}
    if matches!(analysis,Analysis::TransientConfigured{..}){
        // Ramp-response closed form, independent of either integration path.
        let index=actual.signals.iter().position(|s|s.id=="v(out)").unwrap();
        for sample in &actual.samples{let u=sample.time_s/1e-3;let expected=u-1.+(-u).exp();assert!((sample.values[index]-expected).abs()<5e-6);}
    }
}
fn analyses()->Vec<Analysis>{vec![Analysis::OperatingPoint,Analysis::Ac{frequencies_hz:vec![100.,159.15494309189535,1000.],source_phasors:vec![]},Analysis::TransientConfigured{options:TransientConfig{stop_s:1e-3,max_step_s:1e-5,method:Method::Trapezoidal,sources:vec![SourceOverride{id:"V1".into(),waveform:Waveform::Pwl{points:vec![Point{time_s:0.,value:0.},Point{time_s:1e-3,value:1.}]}}],..Default::default()}}]}
#[test]
fn grounded_junction_preserves_rc_physics_in_dc_ac_and_trapezoidal_transient(){for backend in ["lu","faer"]{for analysis in analyses(){compare(backend,analysis);}}}
#[test]
fn even_a_large_valid_grounded_derivative_cannot_erase_an_ordinary_matrix_row(){
    let mut r=request("faer",Analysis::OperatingPoint,true);if let Element::SpiceDiode{model,..}=&mut r.circuit.elements[3]{model.saturation_amps=1e100;}
    let result=run(&r).unwrap();let i=result.signals.iter().position(|s|s.id=="v(out)").unwrap();assert!((result.samples[0].values[i]-1.).abs()<1e-12);
}
proptest::proptest!{
    #![proptest_config(proptest::test_runner::Config{cases:16,rng_seed:proptest::test_runner::RngSeed::Fixed(2026120104),failure_persistence:None,..Default::default()})]
    #[test]
    fn changing_grounded_junction_scales_preserve_zero_port_current(exponent in -30_i32..=100){
        let mut r=request("faer",Analysis::OperatingPoint,true);if let Element::SpiceDiode{model,..}=&mut r.circuit.elements[3]{model.saturation_amps=10_f64.powi(exponent);}
        let result=run(&r).unwrap();let i=result.signals.iter().position(|s|s.id=="i_conduction(D0)").unwrap();proptest::prop_assert_eq!(result.samples[0].values[i],0.);
    }
}

#[test]
fn active_ground_cathode_and_other_nonlinear_laws_keep_their_timestep_routes(){
    let mut r=request("faer",analyses().pop().unwrap(),true);
    if let Element::Voltage{volts,..}=&mut r.circuit.elements[0]{*volts=0.;}
    if let Element::SpiceDiode{p,model,..}=&mut r.circuit.elements[3]{*p=N(2);model.saturation_amps=1e-4;model.thermal_volts=0.1;}
    let m=run(&r).unwrap();let i=m.signals.iter().position(|s|s.id=="v(out)").unwrap();// At0.3V this diode draws more than the source/resistor can supply; the inactive RC trace reaches0.368V.
    assert!(m.samples.last().unwrap().values[i]<0.3);
    let mut r=request("faer",Analysis::TransientConfigured{options:TransientConfig{stop_s:1e-3,max_step_s:5e-4,method:Method::BackwardEuler,..Default::default()}},false);
    r.circuit.elements[0]=Element::Voltage{id:"V1".into(),p:N(1),n:N(0),volts:0.5};
    r.circuit.elements[2]=Element::BehavioralVoltage{id:"B".into(),p:N(2),n:N(0),cp:N(1),cn:N(0),expression:circuit_simulator::expression::Expr::Add(Box::new(circuit_simulator::expression::Expr::Constant(1.)),Box::new(circuit_simulator::expression::Expr::Multiply(Box::new(circuit_simulator::expression::Expr::Constant(2.)),Box::new(circuit_simulator::expression::Expr::Input))))};
    let m=run(&r).unwrap();let i=m.signals.iter().position(|s|s.id=="v(out)").unwrap();assert!(m.samples.iter().all(|s|(s.values[i]-2.).abs()<1e-10));
}
