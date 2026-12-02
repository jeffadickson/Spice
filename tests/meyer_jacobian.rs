//! Exact local derivatives of the existing bounded Meyer partition.
use circuit_simulator::mos1::Mos1Model;
fn model(p: bool) -> Mos1Model { Mos1Model {p_channel:p, oxide_farads:1.7e-9, threshold_volts:if p {-0.8}else{0.8}, beta_amps_per_volt_squared:1e-3,body_effect_sqrt_volts:0.3,surface_potential_volts:0.55,channel_length_modulation_per_volt:0.} }
#[test]
fn exact_values_and_independent_terminal_differences() {
    // Removing body, polarity, source-reversal or partition slopes must fail.
    for p in [false,true] {for reverse in [false,true] {for v in [[0.2,-0.5,0.,-0.2],[0.2,0.4,0.,-0.2],[0.01,0.7,0.,-0.2],[0.3,1.5,0.,-0.2],[2.,1.5,0.,0.2],[0.2,1.1,0.,1.2]] {
        let mut v=v;if reverse {v.swap(0,2);} if p {v=v.map(|x|-x);}
        let m=model(p);let actual=m.meyer_linearize(v).unwrap();
        assert_eq!(actual.capacitances_farads,m.meyer(v).unwrap());
        for terminal in 0..4 {let h=1e-6;let mut a=v;let mut b=v;a[terminal]+=h;b[terminal]-=h;
            let ca=m.meyer(a).unwrap();let cb=m.meyer(b).unwrap();
            for row in 0..3 {let expected=(ca[row]-cb[row])/(2.*h);let got=actual.partials_farads_per_volt[row][terminal];assert!((got-expected).abs()<2e-17,"v={v:?}, row={row}, terminal={terminal}: {got} vs {expected}");}
        }
        for row in actual.partials_farads_per_volt { assert!(row.iter().sum::<f64>().abs()<1e-23); }
    }}}
}
#[test]
fn activation_uses_the_inversion_side_directional_derivative() {
    let mut m=model(false);m.body_effect_sqrt_volts=0.;let v=[0.01,0.525,0.,0.];
    let a=m.meyer_linearize(v).unwrap();let h=1e-8;let mut plus=v;plus[1]+=h;let c=m.meyer(plus).unwrap();
    for row in 0..3 {let expected=(c[row]-a.capacitances_farads[row])/h;assert!((a.partials_farads_per_volt[row][1]-expected).abs()<1e-16);}
    assert!(a.partials_farads_per_volt[1][1]>0.);
}
#[test]
fn malformed_and_unrepresentable_slopes_are_rejected() {
    let m=model(false);for i in 0..4 {for x in [f64::NAN,f64::INFINITY,f64::NEG_INFINITY] {let mut v=[0.2,1.5,0.,0.];v[i]=x;assert!(m.meyer_linearize(v).is_err());}}
    let mut m=m;m.surface_potential_volts=1e-310;m.oxide_farads=f64::MAX;m.threshold_volts=0.;m.body_effect_sqrt_volts=0.;assert!(m.meyer_linearize([1.,-1e-311,0.,0.]).is_err());
    m.oxide_farads=0.;assert_eq!(m.meyer_linearize([0.;4]).unwrap().partials_farads_per_volt,[[0.;4];3]);
}
#[test]
fn zero_drain_voltage_is_smooth_for_both_polarities_in_strong_inversion() {
    for p in [false,true] { let m=model(p);let sign=if p {-1.} else {1.};let v=[0.,sign*1.8,0.,0.];let a=m.meyer_linearize(v).unwrap();
        let h=1e-7;let mut plus=v;let mut minus=v;plus[0]+=h;minus[0]-=h;let cp=m.meyer(plus).unwrap();let cm=m.meyer(minus).unwrap();
        for row in 0..3 {assert!((a.partials_farads_per_volt[row][0]-(cp[row]-cm[row])/(2.*h)).abs()<1e-16);}
    }
}
#[test]
fn reproducible_generated_body_and_triode_gradients() {
    use proptest::{prelude::*,test_runner::{Config,RngSeed,TestRunner}};
    let cfg=Config{cases:96,rng_seed:RngSeed::Fixed(2026120207),failure_persistence:None,..Default::default()};
    TestRunner::new(cfg).run(&(any::<bool>(),any::<bool>(),1_i32..8,-8_i32..4,1_i32..8),|(p,reverse,k,body,ov)|{
        // Offset the lattice from Vbs=0: that continuation is C1 but its
        // second derivative jumps, reducing centered-difference accuracy.
        let m=model(p);let bulk=f64::from(body)/8.-1./16.;let (root,_)=if bulk<=0. {((0.55-bulk).sqrt(),0.)}else{((0.55_f64.sqrt()-bulk/(2.*0.55_f64.sqrt())).max(0.),0.)};
        let x=f64::from(ov)/4.;let gate=0.8+0.3*(root-0.55_f64.sqrt())+x;let drain=x*f64::from(k)/8.;let mut v=[drain,gate,0.,bulk];if reverse {v.swap(0,2);}if p {v=v.map(|z|-z);}
        let a=m.meyer_linearize(v).unwrap();for t in 0..4 {let h=1e-6;let mut plus=v;let mut minus=v;plus[t]+=h;minus[t]-=h;let cp=m.meyer(plus).unwrap();let cm=m.meyer(minus).unwrap();for row in 0..3 {prop_assert!((a.partials_farads_per_volt[row][t]-(cp[row]-cm[row])/(2.*h)).abs()<2e-17);}}
        Ok(())
    }).unwrap();
}
