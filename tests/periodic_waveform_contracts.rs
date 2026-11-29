//! Physical PULSE corners must survive ordinary public fixed-step execution.
use circuit_simulator::{api::{self,Analysis,Request},circuit::{Circuit,Element},
    configured::{Method,TransientConfig},ids::NodeId,sources::SourceOverride,waveform::Waveform};

fn execute(d:f64,r:f64,w:f64,f:f64,p:f64,stop:f64,step:f64,backend:&str)
    -> Vec<circuit_simulator::transient::Sample> {
    let request=Request{schema_version:"1".into(),case_id:"periodic-corners".into(),backend:backend.into(),experiment:None,
        circuit:Circuit{nodes:vec!["0".into(),"out".into()],elements:vec![
            Element::Voltage{id:"V".into(),p:NodeId(1),n:NodeId(0),volts:-0.5},
            Element::Resistor{id:"R".into(),p:NodeId(1),n:NodeId(0),ohms:2.}]},
        analysis:Analysis::TransientConfigured{options:TransientConfig{
            stop_s:stop,max_step_s:step,max_steps:1000,method:Method::BackwardEuler,
            sources:vec![SourceOverride{id:"V".into(),waveform:Waveform::Pulse{
                low:-0.5,high:1.25,delay_s:d,rise_s:r,width_s:w,fall_s:f,period_s:p}}],..Default::default()}}};
    let result=api::run(&request).unwrap();
    assert!(result.complete&&!result.consistency.has_failures());
    assert_eq!(result.samples.first().unwrap().time_s,0.);
    assert_eq!(result.samples.last().unwrap().time_s,stop);
    assert!(result.samples.windows(2).all(|pair|pair[0].time_s<pair[1].time_s));
    // Every retained sample must satisfy the independently specified two-ohm load.
    for sample in &result.samples {assert!((sample.values[0]+2.*sample.values[1]).abs()<1e-12);}
    result.samples
}

#[test]
fn periodic_delayed_corners_survive_steps_longer_than_the_period() {
    for backend in ["lu","faer"] {
        let samples=execute(0.125,0.0625,0.125,0.0625,0.5,2.,2.,backend);
        // Enumerate exact dyadic physical corner times/levels, without asking
        // either waveform breakpoint helper for its own expected answer.
        for cycle in 0..4 {for (offset,level) in [(0.,-0.5),(0.0625,1.25),(0.1875,1.25),(0.25,-0.5)] {
            let time=0.125+f64::from(cycle)*0.5+offset;
            let sample=samples.iter().find(|s|s.time_s==time).expect("missing source corner");
            assert!((sample.values[0]-level).abs()<1e-12);
        }}
    }
}

#[test]
fn periodic_zero_edges_and_closed_stop_do_not_duplicate_committed_rows() {
    for backend in ["lu","faer"] {
        let samples=execute(0.,0.,0.25,0.,0.25,1.,1.,backend);
        for tick in 0..=4 {assert!(samples.iter().any(|s|s.time_s==f64::from(tick)/4.));}
        assert_eq!(samples.len(),5);
    }
}

#[test]
fn periodic_roundoff_keeps_the_earlier_representable_next_cycle_base() {
    // Bounded C# search seed2026112912 case10: a reassociated next-cycle
    // base precedes the prior cycle's tail by one ULP. It must not be skipped.
    let delay=0.0022493039261022602;
    let period=0.05712670944671924;
    let fall=0.057126709446719236;
    let next=0.8020232361801716;
    assert!(next<0.8020232361801717);
    for backend in ["lu","faer"] {
        let samples=execute(delay,0.,0.,fall,period,next+period/4.,period,backend);
        assert!(samples.iter().any(|s|s.time_s==next),"earlier next-cycle base was skipped");
    }
}

#[test]
fn periodic_dyadic_profiles_retain_every_authored_corner() {
    use proptest::{prelude::*,test_runner::{Config,RngSeed,TestRunner}};
    let config=Config{cases:64,rng_seed:RngSeed::Fixed(2026112911),failure_persistence:None,..Default::default()};
    TestRunner::new(config).run(&(0_u32..8,16_u32..32,1_u32..4,1_u32..5,1_u32..4),|(d,p,r,w,f)| {
        let unit=1./16.;let delay=f64::from(d)*unit;let period=f64::from(p)*unit;
        let stop=delay+3.*period+unit;
        let samples=execute(delay,f64::from(r)*unit,f64::from(w)*unit,f64::from(f)*unit,period,stop,stop,"faer");
        for cycle in 0..=3 {for offset in [0,r,r+w,r+w+f] {
            let time=delay+f64::from(cycle)*period+f64::from(offset)*unit;
            if time<=stop {prop_assert!(samples.iter().any(|s|s.time_s==time),"missing {time}");}
        }}
        Ok(())
    }).unwrap();
}
