use circuit_simulator::{adaptive::AdaptiveOptions,backend::DenseLu,compile::compile,
    configured::{self,Method,TransientConfig},netlist::parse,sources::SourceOverride,waveform::Waveform};

#[test]
fn controlled_charge_ac_matches_the_independent_signed_jomega_law() {
    let plan=compile(&parse("title: derivative AC law\nV1 in 0 1\nE1 aux 0 in 0 1\nC1 aux 0 0.002\nF1 in 0 E1 1\n.end\n").unwrap()).unwrap();
    for sample in circuit_simulator::ac::ac(&plan,&[0.,1.,10.,1000.],&DenseLu).unwrap() {
        // Signed branch convention: CCCS=-C*dV/dt, so source I(V1)=+j*w*C.
        let current=&sample.values[2];
        assert!(current.real.abs()<1e-12);
        assert!((current.imag-std::f64::consts::TAU*sample.frequency_hz*0.002).abs()<1e-10);
    }
}

#[test]
fn constrained_charge_startup_resolves_positive_time_derivative_without_erasing_dc_sample() {
    let plan=compile(&parse("title: controlled derivative\nV1 in 0 0\nE1 aux 0 in 0 1\nC1 aux 0 1\nF1 in 0 E1 1\n.end\n").unwrap()).unwrap();
    let config=TransientConfig{stop_s:0.001,max_step_s:1e-5,max_steps:512,method:Method::Trapezoidal,
        linear_trapezoidal_restarts:true,retain_adaptive_midpoints:true,
        sources:vec![SourceOverride{id:"V1".into(),waveform:Waveform::Sine{offset:0.,amplitude:1.,frequency_hz:0.5,phase_rad:0.}}],
        adaptive:Some(AdaptiveOptions{relative:1e-7,current_relative:None,voltage_absolute:1e-9,current_absolute:1e-9,min_step_s:1e-14,max_attempts:4096}),
        ..Default::default()};
    let result=configured::run(&plan,&DenseLu,&config,&false.into()).unwrap();
    // Two non-ground voltages, then V1 and E1 branch currents. The external
    // CCCS transfers -dV/dt, hence I(V1)=+pi*cos(pi*t) at positive time.
    assert_eq!(result.samples[0].values.len(),4);
    assert_eq!(result.samples[0].values[2],0.);
    let mut samples:Vec<_>=result.samples.iter().chain(result.midpoint_history.iter().flatten()).collect();
    samples.sort_by(|a,b|a.time_s.total_cmp(&b.time_s));
    for time in [1e-7,2e-7,4e-7,1e-6] {
        let pair=samples.windows(2).find(|p|p[0].time_s<=time&&p[1].time_s>=time).unwrap();
        let fraction=(time-pair[0].time_s)/(pair[1].time_s-pair[0].time_s);
        let current=pair[0].values[2]+fraction*(pair[1].values[2]-pair[0].values[2]);
        let expected=std::f64::consts::PI*(std::f64::consts::PI*time).cos();
        assert!((current-expected).abs()<1e-6,"t={time}: {current} != {expected}");
    }
}
