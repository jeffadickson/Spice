//! Sampling-boundary and overflow-affine contracts, not statistical RNG qualification.
use circuit_simulator::{error::{ErrorCode,SimResult},sampling::{LogUniformRange,SeededSequence,
    UniformRange,UniformSweepPlan,uniform_values,log_uniform_values}};
fn rejected<T>(r:SimResult<T>){assert_eq!(r.err().expect("invalid recipe accepted").code,ErrorCode::InvalidInput);}

#[test]
fn the_documented_sixty_four_sample_limit_is_inclusive() {
    let range=UniformRange{low:1.,high:2.};
    for count in [1,64] {
        let values=uniform_values(17,count,range).unwrap();assert_eq!(values.len(),count);
        assert!(values.iter().all(|v|v.is_finite()&&*v>=1.&&*v<2.));
        assert_eq!(log_uniform_values(17,count,LogUniformRange{low:1.,high:2.}).unwrap().len(),count);
    }
    for count in [0,65]{rejected(uniform_values(17,count,range));}
    let recipe=UniformSweepPlan{element_id:"R1".into(),seed:17,count:64,range};
    assert_eq!(recipe.materialize().unwrap().values.len(),64);
}

#[test]
fn log_range_validation_rejects_each_nonfinite_endpoint_independently() {
    for bad in [f64::NAN,f64::INFINITY,f64::NEG_INFINITY] {
        rejected(LogUniformRange{low:bad,high:2.}.validate());
        rejected(LogUniformRange{low:1.,high:bad}.validate());
    }
    for(low,high)in [(0.,1.),(-0.,1.),(-1.,2.),(2.,2.),(3.,2.)]{rejected(LogUniformRange{low,high}.validate());}
    assert!(LogUniformRange{low:f64::MIN_POSITIVE,high:f64::MAX}.validate().is_ok());
}

fn check_extreme_affine(seed:u64,count:usize) {
    let mut raw=SeededSequence::new(seed);let mut sampled=SeededSequence::new(seed);
    let range=UniformRange{low:-f64::MAX,high:f64::MAX};
    assert!((range.high-range.low).is_infinite());
    for _ in 0..count {
        let fraction=(raw.next_u64()>>11) as f64/9_007_199_254_740_992.;
        // The independent symmetric-range identity never forms high-low or
        // the implementation's weighted sum. Its normalized factor is dyadic.
        let expected=(2.*fraction-1.)*f64::MAX;
        let actual=sampled.uniform(range).unwrap();
        let rounding_bound=(4.*f64::EPSILON)*f64::MAX;
        assert!(actual.is_finite()&&actual>=range.low&&actual<range.high);
        assert!((actual-expected).abs()<=rounding_bound,"seed {seed}, f={fraction}, actual={actual}, expected={expected}");
    }
}

#[test]
fn opposite_extreme_endpoints_keep_the_recorded_affine_mapping() {
    for seed in [0,1,2026112803,u64::MAX]{check_extreme_affine(seed,64);}
}

proptest::proptest! {
    #![proptest_config(proptest::test_runner::Config{cases:64,
        rng_seed:proptest::test_runner::RngSeed::Fixed(2026112803),..Default::default()})]
    #[test]
    fn overflowing_width_mapping_agrees_for_seeded_word_inputs(seed in proptest::prelude::any::<u64>()) {
        check_extreme_affine(seed,1);
    }
}
