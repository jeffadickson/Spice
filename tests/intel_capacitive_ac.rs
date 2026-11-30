#![cfg(feature = "intel-opencl")]
//! Purely reactive source-constrained AC is a nonsingular, non-SPD MNA profile.
use circuit_simulator::{api::{self, Analysis, Request}, linalg::Matrix, registry::BackendRegistry};
use num_complex::Complex64;
use proptest::{prelude::*, test_runner::{Config, RngSeed, TestRunner}};

struct Session;
impl Drop for Session {
    fn drop(&mut self) { spice_intel_host::shutdown().unwrap(); }
}

fn actual_gpu_preserves_implied_zero_gate_current_in_body_biased_mos_ac() {
    for fixture in [include_str!("../compat/ngspice/meyer-body-triode-n-forward.request.json"),
                    include_str!("../compat/ngspice/meyer-body-triode-n-reverse.request.json"),
                    include_str!("../compat/ngspice/meyer-body-triode-p-forward.request.json"),
                    include_str!("../compat/ngspice/meyer-body-triode-p-reverse.request.json")] {
        let mut request: Request = serde_json::from_str(fixture).unwrap();
        request.backend = "lu".into();
        let reference = api::run(&request).unwrap();
        request.backend = "intel".into();
        let actual = api::run(&request).unwrap();
        assert!(actual.complete && actual.backend.gpu);
        assert_eq!(actual.signals.len(), reference.signals.len());
        assert_eq!(actual.ac_samples.len(), 3);
        for (sample, expected) in actual.ac_samples.iter().zip(&reference.ac_samples) {
            assert_eq!(sample.values.len(), expected.values.len());
            for (value, expected) in sample.values.iter().zip(&expected.values) {
                assert!((value.real - expected.real).abs() < 1e-10);
                assert!((value.imag - expected.imag).abs() < 1e-10);
            }
            // Gate displacement is imaginary for a real drive. The real KCL
            // row implies exactly zero gate current through zero AC voltages,
            // despite that row containing multiple nonzero coefficients.
            let gate = actual.signals.iter().position(|s| s.id == "i(VG)").unwrap();
            assert_eq!(sample.values[gate].real, 0.);
        }
    }
}

#[test]
fn actual_gpu_solves_pure_capacitive_constraints_and_mos_accumulation() {
    let _session = Session;
    // The adapter owns one process-scoped OpenCL context. Keep all related
    // contracts in that lifetime and release it once, including on a panic.
    actual_gpu_preserves_implied_zero_gate_current_in_body_biased_mos_ac();
    for json in [include_str!("../compat/ngspice/meyer-accumulation-linear-capacitor.request.json"),
                 include_str!("../compat/ngspice/meyer-accumulation-ac.request.json")] {
        let mut request: Request = serde_json::from_str(json).unwrap();
        for drive in [Complex64::new(1., 0.), Complex64::new(0., 1.), Complex64::new(0.5, -0.25)] {
            if let Analysis::Ac {source_phasors, ..} = &mut request.analysis {
                let gate = source_phasors.iter_mut().find(|p| p.id == "VG").unwrap();
                gate.real = drive.re; gate.imag = drive.im;
            } else { panic!("fixture must request AC"); }
            for backend in ["lu", "faer", "intel"] {
                request.backend = backend.into();
                let result = api::run(&request).unwrap();
                assert!(result.complete);
                assert_eq!(result.backend.gpu, backend == "intel");
                assert_eq!(result.ac_samples.len(), 3);
                for sample in &result.ac_samples {
                    // All four voltages are independently clamped. Only gate/bulk
                    // source currents carry the known j*omega*C displacement.
                    let current = Complex64::new(0., std::f64::consts::TAU * sample.frequency_hz * 1e-9) * drive;
                    let zero = Complex64::new(0., 0.);
                    let expected = [zero, drive, zero, zero, zero, -current, zero, current];
                    assert_eq!(sample.values.len(), result.signals.len());
                    for (value, expected) in sample.values.iter().zip(expected) {
                        assert!((Complex64::new(value.real, value.imag) - expected).norm() < 1e-10,
                            "{backend}: {value:?} versus {expected:?}");
                    }
                    if sample.values.len() == 9 {
                        assert_eq!(result.signals[8].id, "i_channel(M)");
                        assert!(Complex64::new(sample.values[8].real, sample.values[8].imag).norm() < 1e-12,
                            "separate cutoff conduction observable");
                    } else { assert_eq!(sample.values.len(), 8); }
                }
            }
        }
    }
    // A separate known-solution property varies purely reactive admittance and
    // complex drive. Its original equations have a zero diagonal source row.
    let solver = BackendRegistry::reference().get("intel").unwrap();
    let config = Config {cases: 16, rng_seed: RngSeed::Fixed(2026112914), failure_persistence: None, ..Default::default()};
    TestRunner::new(config).run(&(-15_i32..-5, 1_i32..6, -8_i32..9, -8_i32..9), |(c, f, re, im)| {
        let admittance = std::f64::consts::TAU * 10_f64.powi(c + f);
        let real = Matrix {n: 2, values: vec![0., 1., 1., 0.]};
        let imag = Matrix {n: 2, values: vec![admittance, 0., 0., 0.]};
        let drive = Complex64::new(f64::from(re) / 8., f64::from(im) / 8.);
        let values = solver.solve_complex_rhs(&real, &imag, &[Complex64::new(0., 0.), drive]).unwrap();
        prop_assert!((values[0] - drive).norm() < 1e-10);
        prop_assert!((values[1] + Complex64::new(0., admittance) * drive).norm() < 1e-10);
        Ok(())
    }).unwrap();
}
