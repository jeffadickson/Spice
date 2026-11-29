//! Exact sine response challenges the reported waveform between accepted states.
use circuit_simulator::{backend::DenseLu,backend_faer::FaerSparseLu,circuit::{Circuit,Element},compile::compile,
    configured::{self,TransientConfig},adaptive::AdaptiveOptions,ids::NodeId,
    sources::SourceOverride,waveform::Waveform};

fn plan()->circuit_simulator::compile::CompiledCircuit {
    compile(&Circuit{nodes:vec!["0".into(),"out".into()],elements:vec![
        Element::Voltage{id:"V".into(),p:NodeId(1),n:NodeId(0),volts:0.},
        Element::Resistor{id:"R".into(),p:NodeId(1),n:NodeId(0),ohms:1000.},
    ]}).unwrap()
}
fn options(phase:f64)->TransientConfig {
    TransientConfig{stop_s:1e-8,max_step_s:1e-9,max_steps:20000,
        sources:vec![SourceOverride{id:"V".into(),waveform:Waveform::Sine{
            offset:0.2,amplitude:1.,frequency_hz:1e8,phase_rad:phase}}],
        adaptive:Some(AdaptiveOptions{relative:1e-5,current_relative:None,voltage_absolute:1e-7,
            current_absolute:1e-11,min_step_s:1e-15,max_attempts:40000}),..Default::default()}
}

#[test]
fn adaptive_memoryless_waveforms_retain_between_sample_accuracy_on_both_cpu_providers() {
    for solver in [&DenseLu as &dyn circuit_simulator::linalg::LinearSolver,&FaerSparseLu] {
        for phase in [0.,0.31,1.17,-0.63] {
            let result=configured::run(&plan(),solver,&options(phase),&false.into()).unwrap();
            for k in 0..1025 {
                let t=1e-8*(k as f64+0.37)/1025.;
                let i=result.samples.partition_point(|s|s.time_s<t);
                let (a,b)=(&result.samples[i-1],&result.samples[i]);
                let fraction=(t-a.time_s)/(b.time_s-a.time_s);
                let volts=a.values[0]+fraction*(b.values[0]-a.values[0]);
                let amps=a.values[1]+fraction*(b.values[1]-a.values[1]);
                let expected=0.2+(2.*std::f64::consts::PI*1e8*t+phase).sin();
                assert!((volts-expected).abs()<=1e-6+1e-4*expected.abs(),"phase={phase},t={t},interpolated={volts},exact={expected}");
                assert!((amps+expected/1000.).abs()<=1e-9+1e-4*(expected/1000.).abs());
            }
        }
    }
}

#[test]
fn constant_memoryless_sources_do_not_invent_curvature_rejections() {
    let mut config=options(0.31);
    config.sources[0].waveform=Waveform::Constant{value:0.7};
    let result=configured::run(&plan(),&DenseLu,&config,&false.into()).unwrap();
    assert_eq!(result.report.rejected_steps,0);
    for sample in result.samples {assert!((sample.values[0]-0.7).abs()<1e-14);}
}

#[test]
fn qualified_memoryless_behavioral_voltage_controls_its_interpolated_curve() {
    let plan=compile(&Circuit{nodes:vec!["0".into(),"in".into(),"out".into()],elements:vec![
        Element::Voltage{id:"V".into(),p:NodeId(1),n:NodeId(0),volts:0.3},
        Element::BehavioralVoltage{id:"B".into(),p:NodeId(2),n:NodeId(0),cp:NodeId(1),cn:NodeId(0),
            expression:circuit_simulator::expression::Expr::Exp(Box::new(circuit_simulator::expression::Expr::Input))},
        Element::Resistor{id:"R".into(),p:NodeId(2),n:NodeId(0),ohms:1000.},
    ]}).unwrap();
    let mut config=options(0.31);
    config.sources[0].waveform=Waveform::Pwl{points:vec![
        circuit_simulator::waveform::Point{time_s:0.,value:0.3},
        circuit_simulator::waveform::Point{time_s:1e-8,value:1.2}]};
    let result=configured::run(&plan,&DenseLu,&config,&false.into()).unwrap();
    for k in 0..1025 {
        let t=1e-8*(k as f64+0.37)/1025.;
        let i=result.samples.partition_point(|s|s.time_s<t);
        let (a,b)=(&result.samples[i-1],&result.samples[i]);
        let actual=a.values[1]+(t-a.time_s)/(b.time_s-a.time_s)*(b.values[1]-a.values[1]);
        let expected=(0.3+0.9*t/1e-8).exp();
        assert!((actual-expected).abs()<=1e-6+1e-4*expected.abs());
    }
}

#[test]
fn storage_charge_is_not_classified_as_memoryless_output() {
    for nonlinear in [false,true] {
        let storage=if nonlinear {
            Element::DiodeWithCapacitance{id:"D".into(),p:NodeId(1),n:NodeId(0),
                saturation_amps:1e-9,thermal_volts:0.1,farads:1e-12}
        } else {Element::Capacitor{id:"C".into(),p:NodeId(1),n:NodeId(0),farads:1e-12}};
        let plan=compile(&Circuit{nodes:vec!["0".into(),"out".into()],elements:vec![
            Element::Voltage{id:"V".into(),p:NodeId(1),n:NodeId(0),volts:0.1},storage]}).unwrap();
        let mut config=options(0.31);
        config.sources[0].waveform=Waveform::Constant{value:0.1};
        let result=configured::run(&plan,&DenseLu,&config,&false.into()).unwrap();
        assert!(!result.report.memoryless_interpolation_control);
    }
}

#[test]
fn minimum_step_roundoff_cannot_repeat_a_trial_until_attempt_budget_exhaustion() {
    let mut config=options(0.31);
    config.stop_s=3.+1e-9;
    config.max_step_s=3.;
    config.max_steps=128;
    config.adaptive.as_mut().unwrap().min_step_s=1e-10;
    config.adaptive.as_mut().unwrap().max_attempts=64;
    config.sources[0].waveform=Waveform::DampedSine{offset:0.2,amplitude:1.,frequency_hz:1e8,
        delay_s:3.,damping_per_s:0.,phase_rad:0.31};
    let error=configured::run(&plan(),&DenseLu,&config,&false.into()).err().expect("The selected minimum step cannot resolve this curve");
    assert_eq!(error.code,circuit_simulator::error::ErrorCode::NumericalFailure,
        "A rounded endpoint that cannot shrink is a numerical resolution failure, not 64 identical retries");
}
