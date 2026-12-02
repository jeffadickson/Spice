//! The newly activated Meyer branch must not become a line-search barrier.
use circuit_simulator::{
    api::{self, Analysis, Request},
    circuit::Circuit,
    configured::{Method, TransientConfig},
    sources::SourceOverride,
    waveform::{Point, Waveform},
};
#[test]
fn depletion_to_inversion_branch_converges_with_zero_volt_sense_terminal() {
    let old = 0.5249987178690741;
    let new = old + 2.5e-6;
    let h = 1e-16;
    let oxide = 3.1078294197209996e-17;
    let c:Circuit=serde_json::from_value(serde_json::json!({"nodes":["0","d","g","s"],"elements":[{"kind":"voltage","id":"sense","p":0,"n":1,"volts":0.},{"kind":"voltage","id":"gate","p":2,"n":0,"volts":old},{"kind":"voltage","id":"source","p":3,"n":0,"volts":5.},{"kind":"mos1_channel","id":"m","p":1,"n":3,"gate":2,"bulk":0,"model":{"p_channel":false,"threshold_volts":0.8,"beta_amps_per_volt_squared":0.00096,"body_effect_sqrt_volts":0.3,"surface_potential_volts":0.55,"channel_length_modulation_per_volt":0.,"oxide_farads":oxide}}]})).unwrap();
    let result = api::run(&Request {
        schema_version: "1".into(),
        case_id: "meyer-active-branch".into(),
        circuit: c,
        analysis: Analysis::TransientConfigured {
            options: TransientConfig {
                stop_s: h,
                max_step_s: h,
                max_steps: 10,
                method: Method::Trapezoidal,
                sources: vec![SourceOverride {
                    id: "gate".into(),
                    waveform: Waveform::Pwl {
                        points: vec![
                            Point {
                                time_s: 0.,
                                value: old,
                            },
                            Point {
                                time_s: h,
                                value: new,
                            },
                        ],
                    },
                }],
                ..Default::default()
            },
        },
        backend: "faer".into(),
        experiment: None,
    })
    .unwrap();
    let v = &result.samples.last().unwrap().values;
    assert!((v[1] - new).abs() < 1e-12);
    let cgd = (2. / 3.) * (1. + 2. * (new - 0.8) / 0.55) * oxide;
    let expected = -0.5 * cgd * (new - old) / h;
    assert!(
        (v[3] - expected).abs() < 1e-15,
        "physical sense current {expected}, actual{}",
        v[3]
    );
    assert!(!result.consistency.has_failures());
}

#[test]
fn companion_jacobian_matches_terminal_residual_differences() {
    use circuit_simulator::{
        circuit::Element, compile::compile, ids::NodeId, mos1::Mos1Model, newton,
    };
    // Exercise variable partition and body threshold, in both channel modes and
    // polarities. The independent check differentiates the assembled residual.
    for p_channel in [false, true] {
        for reversed in [false, true] {
            let polarity = if p_channel { -1. } else { 1. };
            let mut trial = [0.12, 1.05, 0., -0.1];
            let mut old = [0.09, 0.94, -0.02, -0.12];
            if reversed {
                trial.swap(0, 2);
                old.swap(0, 2);
            }
            trial = trial.map(|v| v * polarity);
            old = old.map(|v| v * polarity);
            let model = Mos1Model {
                p_channel,
                oxide_farads: 2e-6,
                threshold_volts: 0.8 * polarity,
                beta_amps_per_volt_squared: 1e-3,
                body_effect_sqrt_volts: 0.3,
                surface_potential_volts: 0.55,
                channel_length_modulation_per_volt: 0.,
            };
            let plan = compile(&Circuit {
                nodes: ["0", "d", "g", "s", "b"].map(String::from).to_vec(),
                elements: vec![Element::Mos1Channel {
                    id: "m".into(),
                    p: NodeId(1),
                    gate: NodeId(2),
                    n: NodeId(3),
                    bulk: NodeId(4),
                    model,
                }],
            })
            .unwrap();
            let rhs = [0.; 4];
            let evaluate =
                |v: &[f64]| newton::linearize_backward_euler(&plan, v, &old, 1e-3, &rhs).unwrap();
            let actual = evaluate(&trial);
            for col in 0..4 {
                let mut plus = trial;
                let mut minus = trial;
                plus[col] += 1e-6;
                minus[col] -= 1e-6;
                let a = evaluate(&plus);
                let b = evaluate(&minus);
                for row in 0..4 {
                    let derivative = (a.residual[row] - b.residual[row]) / 2e-6;
                    let stamped = actual.jacobian.values[row * 4 + col];
                    assert!(
                        (derivative - stamped).abs() < 1e-10 + derivative.abs() * 1e-6,
                        "polarity{p_channel} reversed{reversed} row{row} col{col}: {derivative} != {stamped}"
                    );
                }
            }
        }
    }
}

#[test]
fn representable_capacitance_slope_survives_large_displacement_rate() {
    use circuit_simulator::{
        circuit::Element, compile::compile, ids::NodeId, mos1::Mos1Model, newton,
    };
    let plan = compile(&Circuit {
        nodes: ["0", "d", "g", "s", "b"].map(String::from).to_vec(),
        elements: vec![Element::Mos1Channel {
            id: "m".into(),
            p: NodeId(1),
            gate: NodeId(2),
            n: NodeId(3),
            bulk: NodeId(4),
            model: Mos1Model {
                p_channel: false,
                oxide_farads: 1e-200,
                threshold_volts: 0.8,
                beta_amps_per_volt_squared: 1e-200,
                body_effect_sqrt_volts: 0.,
                surface_potential_volts: 0.55,
                channel_length_modulation_per_volt: 0.,
            },
        }],
    })
    .unwrap();
    let old = [1., -1e100, 0., 0.];
    let trial = [1., 0.6, 0., 0.];
    let rhs = [0.; 4];
    let evaluate =
        |v: &[f64]| newton::linearize_backward_euler(&plan, v, &old, 1e-300, &rhs).unwrap();
    let actual = evaluate(&trial);
    assert!(actual.residual.iter().all(|v| v.is_finite()));
    assert!(actual.jacobian.values.iter().all(|v| v.is_finite()));
    let mut plus = trial;
    let mut minus = trial;
    plus[1] += 1e-6;
    minus[1] -= 1e-6;
    let a = evaluate(&plus);
    let b = evaluate(&minus);
    for row in 0..4 {
        let expected = (a.residual[row] - b.residual[row]) / 2e-6;
        let actual = actual.jacobian.values[row * 4 + 1];
        assert!((actual - expected).abs() <= expected.abs() * 1e-8 + 1e-100);
    }
}
