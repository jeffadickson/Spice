//! Accepted-history runtime contracts; the native model is an explicit trusted test dependency.
use circuit_simulator::{
    api::{self, Analysis, Request},
    circuit::Circuit,
    configured::{Method, TransientConfig},
    sources::SourceOverride,
    waveform::{Point, Waveform},
};
fn circuit(text: &str) -> Circuit {
    serde_json::from_str(text).unwrap()
}
#[cfg(feature = "intel-opencl")]
#[test]
#[ignore = "requires actual trusted Windows ABI3 SPICE_LTRA_HOST and Intel FP64 SPICE_INTEL_HOST"]
fn actual_intel_transient_resolves_delayed_short_circuit_current() {
    let c = circuit(
        r#"{"nodes":["0","input","output"],"elements":[{"kind":"voltage","id":"vin","p":1,"n":0,"volts":0},{"kind":"voltage","id":"vout","p":2,"n":0,"volts":0},{"kind":"ltra","id":"o","p":1,"n":0,"p2":2,"n2":0,"model":{"resistance":1e-6,"inductance":2.5e-7,"capacitance":1e-10,"length":1}}]}"#,
    );
    let mut reference = None;
    for backend in ["faer", "intel"] {
        let request = Request {
            schema_version: "1".into(),
            case_id: format!("line-short-{backend}"),
            circuit: c.clone(),
            backend: backend.into(),
            experiment: None,
            analysis: Analysis::TransientConfigured {
                options: TransientConfig {
                    stop_s: 7e-9,
                    max_step_s: 0.1e-9,
                    max_steps: 100,
                    method: Method::Trapezoidal,
                    sources: vec![SourceOverride {
                        id: "vin".into(),
                        waveform: Waveform::Pwl {
                            points: vec![
                                Point {
                                    time_s: 0.,
                                    value: 0.,
                                },
                                Point {
                                    time_s: 1e-9,
                                    value: 1.,
                                },
                                Point {
                                    time_s: 20e-9,
                                    value: 1.,
                                },
                            ],
                        },
                    }],
                    ..Default::default()
                },
            },
        };
        if backend=="intel" && std::env::var_os("SPICE_LTRA_TRACE").is_some() {
            let trace=TraceSolver(std::sync::Mutex::new(Vec::new()),std::sync::Arc::new(circuit_simulator::backend_intel::IntelOpenCl));
            let plan=circuit_simulator::compile::compile(&request.circuit).unwrap();
            let Analysis::TransientConfigured {options}=&request.analysis else {unreachable!()};
            if let Err(error)=circuit_simulator::configured::run(&plan,&trace,options,&false.into()) {
                eprintln!("INTEL_TRACE_ERROR {error} SOLVES {}",serde_json::to_string(&*trace.0.lock().unwrap()).unwrap());
                panic!("actual Intel trace failed");
            }
        }
        let manifest=api::run(&request).unwrap();
        assert!(!manifest.consistency.has_failures());
        for sample in &manifest.samples {
            let input = (sample.time_s / 1e-9).clamp(0., 1.);
            let delayed = ((sample.time_s - 5e-9) / 1e-9).clamp(0., 1.);
            // Before the first round trip at10ns, a shorted lossless line
            // carries twice the incident current at its far terminal. Tiny
            // positive R preserves the admitted DC profile; its correction is
            // below this explicit2e-8A analytical bound.
            for (actual, want) in
                sample
                    .values
                    .iter()
                    .zip([input, 0., -input / 50., 2. * delayed / 50.])
            {
                assert!(
                    (actual - want).abs() < 2e-8,
                    "{backend} t={} actual{actual} expected{want}",
                    sample.time_s
                );
            }
        }
        if let Some(cpu) = &reference {
            let cpu: &Vec<circuit_simulator::transient::Sample> = cpu;
            assert_eq!(manifest.samples.len(), cpu.len());
            for (gpu, cpu) in manifest.samples.iter().zip(cpu) {
                assert_eq!(gpu.time_s, cpu.time_s);
                for (a, b) in gpu.values.iter().zip(&cpu.values) {
                    assert!((a - b).abs() < 2e-10);
                }
            }
        } else {
            reference = Some(manifest.samples);
        }
    }
    spice_intel_host::shutdown().unwrap();
}
#[test]
#[ignore = "requires explicitly selected trusted Windows ABI3 SPICE_LTRA_HOST"]
fn known_delayed_source_corner_is_clipped_and_restarts_trapezoidal_history() {
    let c = circuit(
        r#"{"nodes":["0","source","input","output"],"elements":[{"kind":"voltage","id":"v","p":1,"n":0,"volts":0},{"kind":"resistor","id":"rs","p":1,"n":2,"ohms":50},{"kind":"resistor","id":"rl","p":3,"n":0,"ohms":50},{"kind":"capacitor","id":"c","p":3,"n":0,"farads":1e-12},{"kind":"ltra","id":"o","p":2,"n":0,"p2":3,"n2":0,"model":{"resistance":0.1,"inductance":2.5e-7,"capacitance":1e-10,"length":1}}]}"#,
    );
    let plan = circuit_simulator::compile::compile(&c).unwrap();
    let mut options = TransientConfig {
        stop_s: 6e-9,
        max_step_s: 0.31e-9,
        max_steps: 100,
        method: Method::Trapezoidal,
        linear_trapezoidal_restarts: true,
        sources: vec![SourceOverride {
            id: "v".into(),
            waveform: Waveform::Pulse {
                low: 0.,
                high: 1.,
                delay_s: 0.37e-9,
                rise_s: 0.2e-9,
                fall_s: 0.2e-9,
                width_s: 2e-9,
                period_s: 20e-9,
            },
        }],
        ..Default::default()
    };
    let result = circuit_simulator::configured::run(
        &plan,
        &circuit_simulator::backend::DenseLu,
        &options,
        &false.into(),
    )
    .unwrap();
    let arrival = 0.37e-9 + 5e-9;
    let index = result
        .samples
        .iter()
        .position(|s| (s.time_s - arrival).abs() < 1e-22)
        .expect("first arrival omitted");
    let following = result.samples[index + 1].time_s;
    assert!(result.report.backward_euler_restarts.contains(&following));
    let mut grid: Vec<f64> = (0..=20).map(|n| n as f64 * 0.3e-9).collect();
    // Include every exact published source corner, isolating the omitted line
    // arrival from existing source-grid validation (including rounded sums).
    let sources = circuit_simulator::sources::BoundSources::new(&plan, &options.sources).unwrap();
    let mut cursor = 0.;
    while let Some(event) = sources.next_breakpoint(cursor, options.stop_s) {
        grid.push(event);
        cursor = event;
    }
    grid.push(5e-9);
    grid.sort_by(f64::total_cmp);
    grid.dedup();
    options.stop_s = *grid.last().unwrap();
    options.accepted_times_s = Some(grid);
    let error = circuit_simulator::configured::run(
        &plan,
        &circuit_simulator::backend::DenseLu,
        &options,
        &false.into(),
    )
    .err()
    .unwrap();
    assert!(error.message.contains("delayed source corner"), "{error}");
}
#[test]
#[ignore = "requires explicitly selected trusted Windows ABI3 SPICE_LTRA_HOST"]
fn biased_line_preserves_equilibrium_and_independent_common_modes() {
    let c = circuit(
        r#"{"nodes":["0","p1","n1","p2","n2"],"elements":[{"kind":"voltage","id":"v1","p":1,"n":0,"volts":7},{"kind":"voltage","id":"v2","p":2,"n":0,"volts":2},{"kind":"voltage","id":"v3","p":3,"n":0,"volts":16},{"kind":"voltage","id":"v4","p":4,"n":0,"volts":11},{"kind":"capacitor","id":"c","p":3,"n":4,"farads":1e-12},{"kind":"ltra","id":"o","p":1,"n":2,"p2":3,"n2":4,"model":{"resistance":10,"inductance":2.5e-7,"capacitance":1e-10,"length":1}}]}"#,
    );
    for method in [Method::BackwardEuler, Method::Trapezoidal] {
        let request = Request {
            schema_version: "1".into(),
            case_id: "line-bias".into(),
            circuit: c.clone(),
            analysis: Analysis::TransientConfigured {
                options: TransientConfig {
                    stop_s: 10e-9,
                    max_step_s: 0.1e-9,
                    max_steps: 200,
                    method,
                    ..Default::default()
                },
            },
            backend: "lu".into(),
            experiment: None,
        };
        let manifest = api::run(&request).unwrap();
        assert!(!manifest.consistency.has_failures());
        for sample in &manifest.samples {
            for (actual, want) in sample.values.iter().take(4).zip([7., 2., 16., 11.]) {
                assert!(
                    (actual - want).abs() < 1e-11,
                    "spurious launch {} {actual} {want}",
                    sample.time_s
                );
            }
        }
        assert!(
            manifest
                .consistency
                .checks
                .iter()
                .any(|c| c.id.contains("energy")
                    && c.status == circuit_simulator::audit::CheckStatus::NotChecked)
        );
    }
}
#[test]
#[ignore = "requires explicitly selected trusted Windows ABI3 SPICE_LTRA_HOST"]
fn almost_lossless_matched_line_reproduces_delayed_ramp() {
    let c = circuit(
        r#"{"nodes":["0","source","input","output"],"elements":[{"kind":"voltage","id":"v","p":1,"n":0,"volts":0},{"kind":"resistor","id":"rs","p":1,"n":2,"ohms":50},{"kind":"resistor","id":"rl","p":3,"n":0,"ohms":50},{"kind":"ltra","id":"o","p":2,"n":0,"p2":3,"n2":0,"model":{"resistance":1e-6,"inductance":2.5e-7,"capacitance":1e-10,"length":1}}]}"#,
    );
    for method in [Method::BackwardEuler, Method::Trapezoidal] {
        let config = TransientConfig {
            stop_s: 12e-9,
            max_step_s: 0.1e-9,
            max_steps: 400,
            method,
            sources: vec![SourceOverride {
                id: "v".into(),
                waveform: Waveform::Pwl {
                    points: vec![
                        Point {
                            time_s: 0.,
                            value: 0.,
                        },
                        Point {
                            time_s: 1e-9,
                            value: 1.,
                        },
                        Point {
                            time_s: 20e-9,
                            value: 1.,
                        },
                    ],
                },
            }],
            ..Default::default()
        };
        let plan = circuit_simulator::compile::compile(&c).unwrap();
        let result = circuit_simulator::configured::run(
            &plan,
            &circuit_simulator::backend::DenseLu,
            &config,
            &false.into(),
        )
        .unwrap();
        for point in result.samples {
            let expected = 0.5 * ((point.time_s - 5e-9) / 1e-9).clamp(0., 1.);
            assert!(
                (point.values[2] - expected).abs() < 1e-7,
                "{} {} expected{expected}",
                point.time_s,
                point.values[2]
            );
        }
    }
}

#[test]
#[ignore = "requires explicitly selected trusted Windows ABI3 SPICE_LTRA_HOST"]
fn time_zero_override_establishes_nonzero_dc_line_current() {
    let c = circuit(
        r#"{"nodes":["0","source","input","output"],"elements":[{"kind":"voltage","id":"v","p":1,"n":0,"volts":0},{"kind":"resistor","id":"rs","p":1,"n":2,"ohms":50},{"kind":"resistor","id":"rl","p":3,"n":0,"ohms":50},{"kind":"capacitor","id":"c","p":3,"n":0,"farads":1e-12},{"kind":"ltra","id":"o","p":2,"n":0,"p2":3,"n2":0,"model":{"resistance":10,"inductance":2.5e-7,"capacitance":1e-10,"length":1}}]}"#,
    );
    for method in [Method::BackwardEuler, Method::Trapezoidal] {
        let request = Request {
            schema_version: "1".into(),
            case_id: "line-biased-load".into(),
            circuit: c.clone(),
            analysis: Analysis::TransientConfigured {
                options: TransientConfig {
                    stop_s: 8e-9,
                    max_step_s: 0.1e-9,
                    max_steps: 300,
                    method,
                    sources: vec![SourceOverride {
                        id: "v".into(),
                        waveform: Waveform::Constant { value: 5. },
                    }],
                    ..Default::default()
                },
            },
            backend: "lu".into(),
            experiment: None,
        };
        let manifest = api::run(&request).unwrap();
        for sample in &manifest.samples {
            for (actual, want) in
                sample
                    .values
                    .iter()
                    .zip([5., 5. * 60. / 110., 5. * 50. / 110., -5. / 110.])
            {
                assert!(
                    (actual - want).abs() < 1e-10,
                    "{}: {actual} wanted{want}",
                    sample.time_s
                );
            }
        }
        assert!(!manifest.consistency.has_failures());
    }
}

#[test]
#[ignore = "requires explicitly selected trusted Windows ABI3 SPICE_LTRA_HOST"]
fn adaptive_line_records_support_both_midpoint_publication_modes() {
    let c = circuit(
        r#"{"nodes":["0","source","input","output"],"elements":[{"kind":"voltage","id":"v","p":1,"n":0,"volts":0},{"kind":"resistor","id":"rs","p":1,"n":2,"ohms":50},{"kind":"resistor","id":"rl","p":3,"n":0,"ohms":50},{"kind":"capacitor","id":"c","p":3,"n":0,"farads":1e-12},{"kind":"ltra","id":"o","p":2,"n":0,"p2":3,"n2":0,"model":{"resistance":10,"inductance":2.5e-7,"capacitance":1e-10,"length":1}}]}"#,
    );
    let mut outcomes = Vec::new();
    for retain in [false, true] {
        let request = Request {
            schema_version: "1".into(),
            case_id: "line-adaptive".into(),
            circuit: c.clone(),
            analysis: Analysis::TransientConfigured {
                options: TransientConfig {
                    stop_s: 8e-9,
                    max_step_s: 0.5e-9,
                    max_steps: 4000,
                    method: Method::Trapezoidal,
                    sources: vec![SourceOverride {
                        id: "v".into(),
                        waveform: Waveform::Sine {
                            offset: 0.,
                            amplitude: 1.,
                            frequency_hz: 1e8,
                            phase_rad: 0.,
                        },
                    }],
                    adaptive: Some(circuit_simulator::adaptive::AdaptiveOptions {
                        relative: 1e-4,
                        current_relative: Some(1e-4),
                        voltage_absolute: 1e-7,
                        current_absolute: 1e-9,
                        min_step_s: 1e-14,
                        max_attempts: 20000,
                    }),
                    retain_adaptive_midpoints: retain,
                    ..Default::default()
                },
            },
            backend: "lu".into(),
            experiment: None,
        };
        if std::env::var_os("SPICE_LTRA_TRACE").is_some() {
            let trace = TraceSolver::default();
            let accepted = std::sync::Mutex::new(Vec::<serde_json::Value>::new());
            let plan = circuit_simulator::compile::compile(&request.circuit).unwrap();
            let Analysis::TransientConfigured { options } = &request.analysis else {
                unreachable!()
            };
            let result = circuit_simulator::configured::run_observed(
                &plan,
                &trace,
                options,
                &false.into(),
                |point| {
                    let mut a = accepted.lock().unwrap();
                    a.push(serde_json::json!({"time":point.time_s,"state":point.values}));
                    if a.len() > 3 {
                        a.remove(0);
                    }
                    Ok(())
                },
            );
            if let Err(error) = result {
                eprintln!(
                    "TRACE_ERROR {error} ACCEPTED {} SOLVES {}",
                    serde_json::to_string(&*accepted.lock().unwrap()).unwrap(),
                    serde_json::to_string(&*trace.0.lock().unwrap()).unwrap()
                );
                panic!("trace integration failed");
            }
        }
        let result = api::run(&request).unwrap();
        assert!(!result.consistency.has_failures());
        assert!(result.integration.as_ref().unwrap().retained_midpoints > 0);
        assert!(
            result
                .integration
                .as_ref()
                .unwrap()
                .line_absolute_recoveries
                > 0
        );
        outcomes.push(result);
    }
    for sample in &outcomes[0].samples {
        let other = outcomes[1]
            .samples
            .iter()
            .find(|s| s.time_s.to_bits() == sample.time_s.to_bits())
            .expect("accepted endpoint missing when midpoints published");
        assert_eq!(sample.values, other.values);
    }
    assert!(outcomes[1].samples.len() > outcomes[0].samples.len());
}

/// Diagnostic-only provider wrapper. Preserve exact last dense systems to
/// distinguish provider solve failures from post-increment reconstruction checks.
struct TraceSolver(
    std::sync::Mutex<Vec<serde_json::Value>>,
    std::sync::Arc<dyn circuit_simulator::linalg::LinearSolver>,
);
impl Default for TraceSolver {
    fn default() -> Self {
        Self(
            std::sync::Mutex::new(Vec::new()),
            std::sync::Arc::new(circuit_simulator::backend::DenseLu),
        )
    }
}
impl circuit_simulator::linalg::LinearSolver for TraceSolver {
    fn name(&self) -> &'static str {
        self.1.name()
    }
    fn solve(
        &self,
        a: &circuit_simulator::linalg::Matrix,
        b: &[f64],
    ) -> circuit_simulator::error::SimResult<Vec<f64>> {
        let x = match self.1.solve(a, b) {
            Ok(x)=>x,
            Err(error)=>{
                let mut records=self.0.lock().unwrap();
                records.push(serde_json::json!({"n":a.n,"a":a.values,"b":b,"error":error.to_string()}));
                if records.len()>6 {records.remove(0);}
                return Err(error);
            }
        };
        let sparse = circuit_simulator::sparse::CscMatrix::from_dense(a)?;
        let verdict =
            circuit_simulator::dc::verify_csc_solution(&sparse, b, &x).map_err(|e| e.to_string());
        let mut records = self.0.lock().unwrap();
        records.push(serde_json::json!({"n":a.n,"a":a.values,"b":b,"x":x,"verify":verdict}));
        if records.len() > 6 {
            records.remove(0);
        }
        Ok(x)
    }
}

#[test]
#[ignore = "requires explicitly selected trusted Windows ABI3 SPICE_LTRA_HOST"]
fn native_safe_step_binds_at_non_dyadic_later_absolute_times() {
    let module = std::env::var_os("SPICE_LTRA_HOST").unwrap();
    let native = spice_ltra_host::Model::new(
        std::path::Path::new(&module),
        spice_ltra_host::Parameters {
            resistance: 1000.,
            compact_relative_tolerance: 1e-6,
            ..Default::default()
        },
    )
    .unwrap();
    let cap = native.limits().unwrap().maximum_step;
    assert!(cap < native.limits().unwrap().delay);
    let c: Circuit=serde_json::from_value(serde_json::json!({"nodes":["0","a","b"],"elements":[{"kind":"voltage","id":"va","p":1,"n":0,"volts":5.0},{"kind":"voltage","id":"vb","p":2,"n":0,"volts":5.0},{"kind":"ltra","id":"o","p":1,"n":0,"p2":2,"n2":0,"model":{"resistance":1000.,"inductance":2.5e-7,"capacitance":1e-10,"length":1.},"history_controls":{"breakpoint_relative_tolerance":1.,"breakpoint_absolute_tolerance":1.,"compact_relative_tolerance":1e-6,"compact_absolute_tolerance":1e-12,"step_limit":true,"trunc_dont_cut":false}}]})).unwrap();
    let plan = circuit_simulator::compile::compile(&c).unwrap();
    let result = circuit_simulator::configured::run(
        &plan,
        &circuit_simulator::backend::DenseLu,
        &TransientConfig {
            stop_s: cap * 100.3,
            max_step_s: cap * 2.37,
            max_steps: 500,
            ..Default::default()
        },
        &false.into(),
    )
    .unwrap();
    for pair in result.samples.windows(2) {
        assert!(
            pair[1].time_s - pair[0].time_s <= cap,
            "actual rounded interval exceeded native cap"
        );
    }
}

#[test]
#[ignore = "known original adaptive-grid budget failure; explicit original qualification only"]
fn original_mos_driver_line_runtime_converges() {
    // Opt-in diagnostics retain accepted record counts and trial/event progress
    // during expensive original-deck replay without changing the request.
    if std::env::var_os("RUST_LOG").is_some() {
        let _ = tracing_subscriber::fmt()
            .with_env_filter(tracing_subscriber::EnvFilter::from_default_env())
            .with_writer(std::io::stderr)
            .try_init();
    }
    let request: Request = serde_json::from_str(include_str!(
        "../compat/ngspice/ltra-original-mos-driver.request.json"
    ))
    .unwrap();
    if std::env::var_os("SPICE_LTRA_TRACE").is_some() {
        let trace = TraceSolver(
            std::sync::Mutex::new(Vec::new()),
            std::sync::Arc::new(circuit_simulator::backend_faer::FaerSparseLu),
        );
        let accepted = std::sync::Mutex::new(Vec::<serde_json::Value>::new());
        let plan = circuit_simulator::compile::compile(&request.circuit).unwrap();
        let Analysis::TransientConfigured { options } = &request.analysis else {
            unreachable!()
        };
        let result = circuit_simulator::configured::run_observed(
            &plan,
            &trace,
            options,
            &false.into(),
            |p| {
                let mut a = accepted.lock().unwrap();
                a.push(serde_json::json!({"time":p.time_s,"state":p.values}));
                if a.len() > 3 {
                    a.remove(0);
                }
                Ok(())
            },
        );
        if let Err(error) = result {
            eprintln!(
                "ORIGINAL_TRACE_ERROR {error} NODES {:?} ACCEPTED {} SOLVES {}",
                request.circuit.nodes,
                serde_json::to_string(&*accepted.lock().unwrap()).unwrap(),
                serde_json::to_string(&*trace.0.lock().unwrap()).unwrap()
            );
            panic!("exact original request still fails");
        }
    }
    let result = api::run(&request).unwrap();
    assert!(!result.consistency.has_failures());
    assert!(result.samples.len() > 100);
}
