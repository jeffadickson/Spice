#include "analysis/live_session.hpp"

#include "core/contracts.hpp"
#include "core/simd.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <unordered_map>

namespace spice::analysis {

namespace {

using core::Diagnostic;
using core::StatusCode;
using dae::AnalysisMode;
using dae::EvalContext;
using dae::StampTarget;

[[nodiscard]] double node_voltage(const std::vector<double>& x, core::NodeId n) noexcept {
    if (n.is_ground()) return 0.0;
    const std::size_t idx = static_cast<std::size_t>(n.value - 1u);
    return idx < x.size() ? x[idx] : 0.0;
}

[[nodiscard]] std::string format_si_time(double seconds) {
    const double a = std::abs(seconds);
    std::ostringstream os;
    os << std::setprecision(3);
    if (a >= 1.0) {
        os << seconds << " s";
    } else if (a >= 1.0e-3) {
        os << (seconds * 1.0e3) << " ms";
    } else if (a >= 1.0e-6) {
        os << (seconds * 1.0e6) << " us";
    } else if (a >= 1.0e-9) {
        os << (seconds * 1.0e9) << " ns";
    } else {
        os << (seconds * 1.0e12) << " ps";
    }
    return os.str();
}

void inspect_waveform_timescales(
    const core::Waveform& wf,
    double& min_edge_s,
    double& min_period_s,
    double& max_window_s,
    std::string& primary_driver) {
    if (const auto* p = std::get_if<core::PulseWaveform>(&wf)) {
        if (p->rise_s > 0.0 && p->rise_s < min_edge_s) {
            min_edge_s = p->rise_s;
            primary_driver = "PULSE rise edge (" + format_si_time(p->rise_s) + ")";
        }
        if (p->fall_s > 0.0 && p->fall_s < min_edge_s) {
            min_edge_s = p->fall_s;
            primary_driver = "PULSE fall edge (" + format_si_time(p->fall_s) + ")";
        }
        if (p->width_s > 0.0 && p->width_s * 0.25 < min_edge_s) {
            min_edge_s = p->width_s * 0.25;
        }
        if (p->period_s > 0.0) {
            if (p->period_s < min_period_s) {
                min_period_s = p->period_s;
                if (primary_driver.empty()) {
                    primary_driver = "PULSE period (" + format_si_time(p->period_s) + ")";
                }
            }
            max_window_s = std::max(max_window_s, p->delay_s + 5.0 * p->period_s);
        } else {
            const double span = p->delay_s + p->rise_s + p->width_s + p->fall_s;
            if (span > 0.0) max_window_s = std::max(max_window_s, 3.0 * span);
        }
    } else if (const auto* s = std::get_if<core::SineWaveform>(&wf)) {
        if (s->freq_hz > 0.0) {
            const double period = 1.0 / s->freq_hz;
            if (period < min_period_s) {
                min_period_s = period;
                primary_driver = "SIN f=" + std::to_string(s->freq_hz) + " Hz (T=" + format_si_time(period) + ")";
            }
            max_window_s = std::max(max_window_s, s->delay_s + 5.0 * period);
        }
    } else if (const auto* pwl = std::get_if<core::PwlWaveform>(&wf)) {
        for (std::size_t i = 1; i < pwl->points.size(); ++i) {
            const double dt = pwl->points[i].time_s - pwl->points[i - 1].time_s;
            if (dt > 0.0 && dt < min_edge_s) {
                min_edge_s = dt;
                primary_driver = "PWL segment (" + format_si_time(dt) + ")";
            }
        }
        if (!pwl->points.empty()) {
            max_window_s = std::max(max_window_s, pwl->delay_s + pwl->points.back().time_s);
        }
    } else if (const auto* ex = std::get_if<core::ExpWaveform>(&wf)) {
        if (ex->tau1_s > 0.0 && ex->tau1_s < min_period_s) {
            min_period_s = ex->tau1_s;
            primary_driver = "EXP tau1 (" + format_si_time(ex->tau1_s) + ")";
        }
        max_window_s = std::max(max_window_s, std::max(ex->td1_s, ex->td2_s) + 5.0 * std::max(ex->tau1_s, ex->tau2_s));
    } else if (const auto* pat = std::get_if<core::PatWaveform>(&wf)) {
        if (pat->bit_period_s > 0.0 && pat->bit_period_s < min_period_s) {
            min_period_s = pat->bit_period_s;
            primary_driver = "PAT bit period (" + format_si_time(pat->bit_period_s) + ")";
        }
        if (pat->rise_s > 0.0 && pat->rise_s < min_edge_s) {
            min_edge_s = pat->rise_s;
        }
        const double total = pat->delay_s + pat->bit_period_s * static_cast<double>(std::max<std::size_t>(1u, pat->bits.size()));
        max_window_s = std::max(max_window_s, total);
    } else if (const auto* am = std::get_if<core::AmWaveform>(&wf)) {
        const double f_hi = std::max(am->fc_hz, am->fm_hz);
        if (f_hi > 0.0) {
            const double period = 1.0 / f_hi;
            if (period < min_period_s) {
                min_period_s = period;
                primary_driver = "AM carrier (" + format_si_time(period) + ")";
            }
            if (am->fm_hz > 0.0) {
                max_window_s = std::max(max_window_s, am->delay_s + 2.0 / am->fm_hz);
            }
        }
    }
}

}  // namespace

AutoTimestepRecommendation recommend_auto_timestep(const core::Circuit& circuit) {
    constexpr double kInf = std::numeric_limits<double>::infinity();
    double min_edge_s = kInf;
    double min_period_s = kInf;
    double max_window_s = 0.0;
    std::string primary_driver;

    double min_r = kInf, max_r = 0.0;
    double min_c = kInf, max_c = 0.0;
    double min_l = kInf, max_l = 0.0;
    std::size_t active_pair_count = 0;
    std::size_t time_varying_sources = 0;

    for (const auto& elem : circuit.elements) {
        if (const auto* v = std::get_if<core::VoltageSourceSpec>(&elem)) {
            if (v->transient_waveform.has_value() &&
                !std::holds_alternative<core::DcWaveform>(*v->transient_waveform)) {
                ++time_varying_sources;
                inspect_waveform_timescales(*v->transient_waveform, min_edge_s, min_period_s, max_window_s, primary_driver);
            }
        } else if (const auto* i = std::get_if<core::CurrentSourceSpec>(&elem)) {
            if (i->transient_waveform.has_value() &&
                !std::holds_alternative<core::DcWaveform>(*i->transient_waveform)) {
                ++time_varying_sources;
                inspect_waveform_timescales(*i->transient_waveform, min_edge_s, min_period_s, max_window_s, primary_driver);
            }
        } else if (const auto* r = std::get_if<core::ResistorSpec>(&elem)) {
            if (r->ohms > 0.0) {
                min_r = std::min(min_r, r->ohms);
                max_r = std::max(max_r, r->ohms);
            }
        } else if (const auto* c = std::get_if<core::CapacitorSpec>(&elem)) {
            if (c->farads > 0.0) {
                min_c = std::min(min_c, c->farads);
                max_c = std::max(max_c, c->farads);
            }
        } else if (const auto* l = std::get_if<core::InductorSpec>(&elem)) {
            if (l->henries > 0.0) {
                min_l = std::min(min_l, l->henries);
                max_l = std::max(max_l, l->henries);
            }
        } else if (std::holds_alternative<core::BjtSpec>(elem) ||
                   std::holds_alternative<core::MosfetSpec>(elem)) {
            ++active_pair_count;
        }
    }

    double passive_tau_fast = kInf;
    double passive_tau_slow = 0.0;
    if (std::isfinite(min_r) && std::isfinite(min_c)) {
        passive_tau_fast = std::min(passive_tau_fast, min_r * min_c);
        passive_tau_slow = std::max(passive_tau_slow, max_r * max_c);
    }
    if (std::isfinite(min_l) && std::isfinite(min_c)) {
        const double lc_period = 2.0 * 3.14159265358979323846 * std::sqrt(min_l * min_c);
        const double lc_slow = 2.0 * 3.14159265358979323846 * std::sqrt(max_l * max_c);
        passive_tau_fast = std::min(passive_tau_fast, lc_period);
        passive_tau_slow = std::max(passive_tau_slow, lc_slow);
    }
    if (std::isfinite(min_l) && max_r > 0.0) {
        passive_tau_fast = std::min(passive_tau_fast, min_l / max_r);
        if (std::isfinite(min_r) && min_r > 0.0) {
            passive_tau_slow = std::max(passive_tau_slow, max_l / min_r);
        }
    }

    AutoTimestepRecommendation rec{};
    double candidate_step = kInf;
    if (std::isfinite(min_period_s)) {
        candidate_step = std::min(candidate_step, min_period_s / 40.0);
    }
    if (std::isfinite(min_edge_s)) {
        /* Resolve fast edges with at least 4 samples without forcing absurdly tiny steps vs stop_s */
        candidate_step = std::min(candidate_step, min_edge_s / 4.0);
    }
    if (!std::isfinite(candidate_step) && std::isfinite(passive_tau_fast)) {
        candidate_step = passive_tau_fast / 40.0;
        primary_driver = "passive RC/LC time constant (" + format_si_time(passive_tau_fast) + ")";
    }
    if (!std::isfinite(candidate_step)) {
        candidate_step = 1.0e-5;
        primary_driver = "DC/static default";
    }

    double stop = max_window_s;
    if (stop <= 0.0) {
        if (passive_tau_slow > 0.0) {
            stop = 5.0 * passive_tau_slow;
        } else if (std::isfinite(min_period_s)) {
            stop = 5.0 * min_period_s;
        } else {
            stop = 1.0e-3;
        }
    }
    /* Keep default interactive run responsive (between 50 and 4000 steps). */
    const double min_practical_step = stop / 4000.0;
    const double max_practical_step = stop / 50.0;
    const double chosen_step = std::clamp(candidate_step, min_practical_step, max_practical_step);

    rec.step_s = std::clamp(chosen_step, 1.0e-12, 1.0);
    rec.stop_s = std::max(stop, rec.step_s * 50.0);
    rec.fastest_feature_s = std::min({min_edge_s, min_period_s, passive_tau_fast});
    if (!std::isfinite(rec.fastest_feature_s)) {
        rec.fastest_feature_s = rec.step_s * 10.0;
    }
    /* Hint an oscillator kick when there are >= 2 active transistors and reactive parts with no AC/PULSE drive. */
    rec.symmetric_oscillator_hint =
        (time_varying_sources == 0u && active_pair_count >= 2u && (std::isfinite(min_c) || std::isfinite(min_l)));

    std::ostringstream reason;
    reason << "Selected dt=" << format_si_time(rec.step_s)
           << ", stop=" << format_si_time(rec.stop_s)
           << " from " << (primary_driver.empty() ? "circuit dynamics" : primary_driver);
    if (rec.symmetric_oscillator_hint) {
        reason << " (DC-driven multi-transistor reactive topology: consider a small startup kick if symmetric)";
    }
    rec.reason = reason.str();
    return rec;
}

PowerLedger compute_power_ledger(
    const devices::CompiledPlan& plan,
    const std::vector<double>& x,
    double time_s,
    double temperature_k,
    const std::vector<double>* x_prev,
    double dt_s) {
    PowerLedger ledger{};
    ledger.components.reserve(plan.circuit.elements.size());

    const bool has_dvdt = (x_prev != nullptr && x_prev->size() == x.size() && dt_s > 0.0);
    const double vt = 1.380649e-23 * temperature_k / 1.602176634e-19;
    std::unordered_map<std::string, std::size_t> unk_by_name;
    unk_by_name.reserve(plan.signals.size());
    for (std::size_t ui = 0u; ui < plan.signals.size(); ++ui) {
        unk_by_name.emplace(plan.signals[ui].id, ui);
    }

    for (const auto& elem : plan.circuit.elements) {
        ComponentPowerSample s{};
        if (const auto* r = std::get_if<core::ResistorSpec>(&elem)) {
            s.id = r->id;
            s.kind = "R";
            s.voltage_v = node_voltage(x, r->p) - node_voltage(x, r->n);
            s.current_a = (r->ohms > 0.0) ? (s.voltage_v / r->ohms) : 0.0;
            s.power_w = s.voltage_v * s.current_a;
            ledger.total_dissipated_w += std::max(0.0, s.power_w);
        } else if (const auto* c = std::get_if<core::CapacitorSpec>(&elem)) {
            s.id = c->id;
            s.kind = "C";
            s.voltage_v = node_voltage(x, c->p) - node_voltage(x, c->n);
            if (has_dvdt) {
                const double v_prev = node_voltage(*x_prev, c->p) - node_voltage(*x_prev, c->n);
                s.current_a = c->farads * (s.voltage_v - v_prev) / dt_s;
            } else {
                s.current_a = 0.0;
            }
            s.power_w = s.voltage_v * s.current_a;
            ledger.net_reactive_w += s.power_w;
        } else if (const auto* l = std::get_if<core::InductorSpec>(&elem)) {
            s.id = l->id;
            s.kind = "L";
            s.voltage_v = node_voltage(x, l->p) - node_voltage(x, l->n);
            if (auto it = plan.branch_unknowns.find(l->id);
                it != plan.branch_unknowns.end() && it->second.value < x.size()) {
                s.current_a = x[it->second.value];
            }
            s.power_w = s.voltage_v * s.current_a;
            ledger.net_reactive_w += s.power_w;
        } else if (const auto* v = std::get_if<core::VoltageSourceSpec>(&elem)) {
            s.id = v->id;
            s.kind = "V";
            s.voltage_v = node_voltage(x, v->p) - node_voltage(x, v->n);
            if (auto it = plan.branch_unknowns.find(v->id);
                it != plan.branch_unknowns.end() && it->second.value < x.size()) {
                s.current_a = x[it->second.value];
            }
            /* Passive sign convention: I(V) enters + terminal, so P < 0 means sourcing power. */
            s.power_w = s.voltage_v * s.current_a;
            if (s.power_w < 0.0) {
                ledger.total_sourced_w += -s.power_w;
            } else {
                ledger.total_dissipated_w += s.power_w;
            }
        } else if (const auto* i = std::get_if<core::CurrentSourceSpec>(&elem)) {
            s.id = i->id;
            s.kind = "I";
            s.voltage_v = node_voltage(x, i->p) - node_voltage(x, i->n);
            s.current_a = i->transient_waveform.has_value()
                              ? core::evaluate_waveform(*i->transient_waveform, time_s)
                              : i->dc_amps;
            s.power_w = s.voltage_v * s.current_a;
            if (s.power_w < 0.0) {
                ledger.total_sourced_w += -s.power_w;
            } else {
                ledger.total_dissipated_w += s.power_w;
            }
        } else if (const auto* d = std::get_if<core::DiodeSpec>(&elem)) {
            s.id = d->id;
            s.kind = "D";
            const double vp = node_voltage(x, d->p);
            const double vn = node_voltage(x, d->n);
            s.voltage_v = vp - vn;
            if (d->rs_ohms > 0.0) {
                if (auto it = unk_by_name.find("v(" + d->id + ":int)");
                    it != unk_by_name.end() && it->second < x.size()) {
                    const double scale = std::max(1.0e-30, d->area * d->m_mult);
                    const double dt = temperature_k - (d->tnom_c + 273.15);
                    const double rs_eff = std::max(
                        1.0e-9, (d->rs_ohms / scale) * (1.0 + d->trs1 * dt + d->trs2 * dt * dt));
                    s.current_a = (vp - x[it->second]) / rs_eff;
                } else {
                    const double nvt = std::max(1.0e-6, d->n_emission * vt);
                    const double expo = std::clamp(s.voltage_v / nvt, -80.0, 80.0);
                    s.current_a = d->area * d->m_mult * (d->is_amps * std::expm1(expo) + d->gmin_siemens * s.voltage_v);
                }
            } else {
                const double nvt = std::max(1.0e-6, d->n_emission * vt);
                const double expo = std::clamp(s.voltage_v / nvt, -80.0, 80.0);
                s.current_a = d->area * d->m_mult * (d->is_amps * std::expm1(expo) + d->gmin_siemens * s.voltage_v);
            }
            s.power_w = s.voltage_v * s.current_a;
            ledger.total_dissipated_w += std::max(0.0, s.power_w);
        } else if (const auto* m = std::get_if<core::MosfetSpec>(&elem)) {
            s.id = m->id;
            s.kind = "M";
            const double vd = node_voltage(x, m->d);
            const double vg = node_voltage(x, m->g);
            const double vs = node_voltage(x, m->s);
            const double sign = m->is_pmos ? -1.0 : 1.0;
            const double vgs = sign * (vg - vs);
            const double vds = sign * (vd - vs);
            const double vth = std::abs(m->vth0_volts);
            double ids = 0.0;
            if (vgs > vth && vds > 0.0) {
                const double beta = m->m_mult * m->kp_a_per_v2 * (m->w_m / std::max(1.0e-9, m->l_m));
                const double vov = vgs - vth;
                ids = (vds < vov)
                          ? beta * (vov * vds - 0.5 * vds * vds) * (1.0 + m->lambda_per_v * vds)
                          : 0.5 * beta * vov * vov * (1.0 + m->lambda_per_v * vds);
            }
            s.voltage_v = vd - vs;
            s.current_a = sign * ids;
            s.power_w = std::abs(s.voltage_v * s.current_a);
            ledger.total_dissipated_w += s.power_w;
        } else if (const auto* b = std::get_if<core::BjtSpec>(&elem)) {
            s.id = b->id;
            s.kind = "Q";
            const double vc = node_voltage(x, b->c);
            const double vb = node_voltage(x, b->b);
            const double ve = node_voltage(x, b->e);
            const double sign = b->is_pnp ? -1.0 : 1.0;
            const double vbe = sign * (vb - ve);
            const double vce = sign * (vc - ve);
            const double ic = b->area * b->m_mult * b->is_amps *
                              std::expm1(std::clamp(vbe / std::max(1.0e-6, b->nf * vt), -60.0, 40.0));
            s.voltage_v = vc - ve;
            s.current_a = sign * ic;
            s.power_w = std::abs(vce * ic);
            ledger.total_dissipated_w += s.power_w;
        } else {
            continue;
        }
        ledger.components.push_back(std::move(s));
    }

    ledger.balance_error_w = (ledger.total_dissipated_w + ledger.net_reactive_w) - ledger.total_sourced_w;
    if (ledger.total_sourced_w > 1.0e-18) {
        const double delivered = std::max(0.0, ledger.total_dissipated_w + std::max(0.0, ledger.net_reactive_w));
        ledger.efficiency_pct = std::clamp(100.0 * delivered / ledger.total_sourced_w, 0.0, 100.0);
    }
    return ledger;
}

Diagnostic LiveSession::compile_and_prepare_solver(const core::Circuit& circuit) {
    devices::CompiledPlan new_plan{};
    const std::uint64_t nnz_budget =
        std::max<std::uint64_t>(static_cast<std::uint64_t>(circuit.elements.size()) * 64u, 4096u);
    if (auto d = devices::compile_circuit(circuit, new_plan, nnz_budget); !d.ok()) {
        return d;
    }
    std::unique_ptr<linalg::RealLinearSolver> new_solver;
    if (auto d = linalg::create_real_solver(opts_.common.backend, new_solver); !d.ok()) {
        return d;
    }
    if (auto d = new_solver->analyze(new_plan.pattern); !d.ok()) {
        return d;
    }
    plan_ = std::move(new_plan);
    solver_ = std::move(new_solver);
    return Diagnostic::success();
}

Diagnostic LiveSession::evaluate_current_state(
    std::vector<double>& out_f,
    std::vector<double>& out_q) {
    const std::uint32_t dim = plan_.unknown_count();
    out_f.assign(dim, 0.0);
    out_q.assign(dim, 0.0);
    std::vector<double> g_vals(plan_.pattern.nnz(), 0.0);
    std::vector<double> c_vals(plan_.pattern.nnz(), 0.0);
    EvalContext ctx{t_prev_, opts_.common.temperature_k, AnalysisMode::Transient, x_prev_};
    StampTarget target{out_f, out_q, g_vals, c_vals};
    if (auto d = plan_.evaluate_all(ctx, target); !d.ok()) {
        return d;
    }
    plan_.commit_all_trials();
    return Diagnostic::success();
}

Diagnostic LiveSession::initialize(const core::Circuit& circuit, const LiveSessionOptions& opts) {
    opts_ = opts;
    if (auto d = compile_and_prepare_solver(circuit); !d.ok()) {
        return d;
    }
    plan_.reset_transient_history();

    const std::uint32_t dim = plan_.unknown_count();
    t_prev_ = 0.0;
    t_prev2_ = 0.0;
    last_dt_ = 0.0;
    steps_since_restart_ = 0;
    total_steps_ = 0;

    if (opts_.startup == StartupMode::OperatingPoint) {
        AnalysisCommonOptions op_opts = opts_.common;
        op_opts.enable_audits = false;
        OpResult op{};
        if (auto d = run_op(plan_, op_opts, op); !d.ok()) {
            return d;
        }
        x_prev_ = std::move(op.values);
    } else {
        x_prev_.assign(dim, 0.0);
        for (const auto& elem : plan_.circuit.elements) {
            if (const auto* c = std::get_if<core::CapacitorSpec>(&elem); c && c->ic_volts.has_value()) {
                if (!c->p.is_ground() && c->n.is_ground() && static_cast<std::size_t>(c->p.value - 1u) < dim) {
                    x_prev_[c->p.value - 1u] = *c->ic_volts;
                } else if (c->p.is_ground() && !c->n.is_ground() && static_cast<std::size_t>(c->n.value - 1u) < dim) {
                    x_prev_[c->n.value - 1u] = -(*c->ic_volts);
                }
            } else if (const auto* l = std::get_if<core::InductorSpec>(&elem); l && l->ic_amps.has_value()) {
                if (auto it = plan_.branch_unknowns.find(l->id); it != plan_.branch_unknowns.end()) {
                    x_prev_[it->second.value] = *l->ic_amps;
                }
            }
        }
    }

    x_prev2_ = x_prev_;
    if (auto d = evaluate_current_state(f_prev_, q_prev_); !d.ok()) {
        return d;
    }
    q_prev2_ = q_prev_;
    history_.clear();
    history_.push_back(TransientSample{t_prev_, x_prev_});
    has_complete_history_ = true;
    initialized_ = true;
    return Diagnostic::success();
}

Diagnostic LiveSession::hot_swap_circuit(
    const core::Circuit& new_circuit,
    LiveHotSwapReport& out_report) {
    if (!initialized_) {
        if (auto d = initialize(new_circuit, opts_); !d.ok()) {
            return d;
        }
        out_report = LiveHotSwapReport{0u, 0u, plan_.unknown_count(), t_prev_};
        return Diagnostic::success();
    }

    /* Capture canonical name -> value map from the running state before replacing plan_. */
    std::unordered_map<std::string, double> old_nodes;
    old_nodes.reserve(plan_.node_unknown_count);
    for (std::uint32_t i = 0; i < plan_.node_unknown_count && i < x_prev_.size(); ++i) {
        const std::uint32_t node_idx = i + 1u;
        if (node_idx < plan_.circuit.nodes.size()) {
            old_nodes[plan_.circuit.nodes[node_idx]] = x_prev_[i];
        }
    }
    std::unordered_map<std::string, double> old_branches;
    old_branches.reserve(plan_.branch_unknowns.size());
    for (const auto& [id, idx] : plan_.branch_unknowns) {
        if (idx.value < x_prev_.size()) {
            old_branches[id] = x_prev_[idx.value];
        }
    }

    if (auto d = compile_and_prepare_solver(new_circuit); !d.ok()) {
        return d;
    }

    const std::uint32_t dim = plan_.unknown_count();
    std::vector<double> x_mapped(dim, 0.0);
    std::size_t preserved_nodes = 0;
    std::size_t preserved_branches = 0;

    for (std::uint32_t i = 0; i < plan_.node_unknown_count; ++i) {
        const std::uint32_t node_idx = i + 1u;
        if (node_idx < plan_.circuit.nodes.size()) {
            if (auto it = old_nodes.find(plan_.circuit.nodes[node_idx]); it != old_nodes.end()) {
                x_mapped[i] = it->second;
                ++preserved_nodes;
            }
        }
    }
    for (const auto& [id, idx] : plan_.branch_unknowns) {
        if (auto it = old_branches.find(id); it != old_branches.end() && idx.value < dim) {
            x_mapped[idx.value] = it->second;
            ++preserved_branches;
        }
    }

    x_prev_ = std::move(x_mapped);
    x_prev2_ = x_prev_;
    /*
     * Re-evaluate Q(x_mapped, t_prev_) under the NEW plan:
     *   - Surviving capacitors hold Q_new = C_new * V_old -> next BE step enforces V_new(t+) = V_old!
     *   - Surviving inductors hold Q_new = L_new * I_old -> next BE step enforces I_new(t+) = I_old!
     * Resetting steps_since_restart_ = 0 forces one damped Backward Euler step before resuming
     * 2nd-order Trapezoidal/BDF2 so topology jumps never induce trapezoidal ringing.
     */
    if (auto d = evaluate_current_state(f_prev_, q_prev_); !d.ok()) {
        return d;
    }
    q_prev2_ = q_prev_;
    steps_since_restart_ = 0;
    t_prev2_ = t_prev_;

    out_report = LiveHotSwapReport{preserved_nodes, preserved_branches, dim, t_prev_};
    return Diagnostic::success();
}

Diagnostic LiveSession::reset() {
    if (!initialized_) {
        return Diagnostic::error(StatusCode::InvalidArgument, "live session is not initialized");
    }
    core::Circuit ckt_copy = plan_.circuit;
    return initialize(ckt_copy, opts_);
}

std::vector<std::string> LiveSession::signal_names() const {
    const std::uint32_t dim = plan_.unknown_count();
    std::vector<std::string> names(dim);
    for (std::uint32_t i = 0; i < plan_.node_unknown_count; ++i) {
        const std::uint32_t node_idx = i + 1u;
        names[i] = (node_idx < plan_.circuit.nodes.size())
                       ? ("V(" + plan_.circuit.nodes[node_idx] + ")")
                       : ("V(n" + std::to_string(node_idx) + ")");
    }
    for (const auto& [id, idx] : plan_.branch_unknowns) {
        if (idx.value < dim) {
            names[idx.value] = "I(" + id + ")";
        }
    }
    return names;
}

Diagnostic LiveSession::step_chunk(
    double dt_s,
    std::size_t step_count,
    LiveChunkResult& out_chunk) {
    if (!initialized_) {
        return Diagnostic::error(StatusCode::InvalidArgument, "live session is not initialized");
    }
    if (!std::isfinite(dt_s) || dt_s <= 0.0 || step_count == 0u || step_count > 100'000u) {
        return Diagnostic::error(StatusCode::InvalidArgument, "invalid live step dt_s or step_count");
    }

    const std::uint32_t dim = plan_.unknown_count();
    LiveChunkResult chunk{};
    chunk.backend_name = solver_->name();
    chunk.signal_names = signal_names();
    chunk.samples.reserve(step_count);

    std::vector<double> x_curr(dim, 0.0);
    std::vector<double> f_curr(dim, 0.0), q_curr(dim, 0.0);
    std::vector<double> history(dim, 0.0);
    std::vector<double> g_vals(plan_.pattern.nnz(), 0.0), c_vals(plan_.pattern.nnz(), 0.0);
    std::vector<double> a_vals(plan_.pattern.nnz(), 0.0);
    std::vector<double> x_zero(dim, 0.0), f0(dim, 0.0), q0(dim, 0.0), rhs(dim, 0.0);

    std::vector<double> x_before_last = x_prev_;
    double last_used_h = dt_s;

    for (std::size_t step = 0; step < step_count; ++step) {
        const double target_t = t_prev_ + dt_s;
        const double eps = 1.0e-12 * std::max(1.0, target_t);
        std::vector<double> breakpoints = plan_.collect_breakpoints(t_prev_, target_t);
        std::size_t bp_idx = 0;
        double sub_h = dt_s;
        bool force_be = (steps_since_restart_ == 0u);
        std::size_t sub_attempts = 0;

        while (t_prev_ + eps < target_t) {
            while (bp_idx < breakpoints.size() && breakpoints[bp_idx] <= t_prev_ + eps) {
                ++bp_idx;
            }
            const double next_stop =
                (bp_idx < breakpoints.size() && breakpoints[bp_idx] < target_t - eps)
                    ? breakpoints[bp_idx]
                    : target_t;
            const double rem = next_stop - t_prev_;
            double h = std::min(sub_h, rem);
            const double t_curr = (t_prev_ + h >= next_stop - eps) ? next_stop : (t_prev_ + h);
            h = t_curr - t_prev_;
            if (h <= 0.0) break;

            const bool use_be = force_be || (opts_.method == IntegrationMethod::BackwardEuler);
            const bool use_bdf2 = !use_be && (opts_.method == IntegrationMethod::Bdf2 && steps_since_restart_ >= 1u);

            double alpha = 0.0;
            if (use_be) {
                alpha = 1.0 / h;
                for (std::uint32_t i = 0; i < dim; ++i) {
                    history[i] = -alpha * q_prev_[i];
                }
            } else if (use_bdf2) {
                const double h_prev = std::max(1.0e-15, t_prev_ - t_prev2_);
                const double r = h / h_prev;
                const double a0 = (1.0 + 2.0 * r) / (h * (1.0 + r));
                const double a1 = -(1.0 + r) / h;
                const double a2 = (r * r) / (h * (1.0 + r));
                alpha = a0;
                for (std::uint32_t i = 0; i < dim; ++i) {
                    history[i] = a1 * q_prev_[i] + a2 * q_prev2_[i];
                }
            } else {
                alpha = 2.0 / h;
                for (std::uint32_t i = 0; i < dim; ++i) {
                    history[i] = f_prev_[i] - alpha * q_prev_[i];
                }
            }

            bool converged = false;
            if (plan_.has_nonlinear) {
                x_curr = x_prev_;
                solver::NewtonProblem prob{};
                prob.time_s = t_curr;
                prob.temperature_k = opts_.common.temperature_k;
                prob.mode = AnalysisMode::Transient;
                prob.alpha = alpha;
                prob.history = history;

                solver::NewtonReport nrep{};
                if (auto d = solver::solve_newton(plan_, *solver_, prob, opts_.common.newton_options, x_curr, nrep);
                    d.ok()) {
                    converged = true;
                    chunk.total_newton_iterations += nrep.iterations;
                    chunk.worst_backward_error = std::max(chunk.worst_backward_error, nrep.worst_backward_error);
                }
            } else {
                std::fill(f0.begin(), f0.end(), 0.0);
                std::fill(q0.begin(), q0.end(), 0.0);
                std::fill(g_vals.begin(), g_vals.end(), 0.0);
                std::fill(c_vals.begin(), c_vals.end(), 0.0);
                EvalContext ctx0{t_curr, opts_.common.temperature_k, AnalysisMode::Transient, x_zero};
                StampTarget target0{f0, q0, g_vals, c_vals};
                if (auto d = plan_.evaluate_all(ctx0, target0); !d.ok()) return d;

                const std::size_t nnz = plan_.pattern.nnz();
                for (std::size_t k = 0; k < nnz; ++k) {
                    a_vals[k] = g_vals[k] + alpha * c_vals[k];
                }
                for (std::uint32_t i = 0; i < dim; ++i) {
                    rhs[i] = -(f0[i] + alpha * q0[i] + history[i]);
                }
                if (auto d = solver_->factor(a_vals); !d.ok()) return d;
                if (auto d = solver_->solve(rhs, x_curr); !d.ok()) return d;
                const double berr = linalg::real_backward_error(plan_.pattern, a_vals, x_curr, rhs);
                chunk.worst_backward_error = std::max(chunk.worst_backward_error, berr);
                converged = true;
            }

            if (!converged) {
                if (sub_attempts >= 8u || sub_h <= 1.0e-15) {
                    return Diagnostic::error(
                        StatusCode::NumericalFailure, "live transient step failed to converge after halving");
                }
                sub_h *= 0.5;
                force_be = true;
                ++sub_attempts;
                continue;
            }

            std::fill(f_curr.begin(), f_curr.end(), 0.0);
            std::fill(q_curr.begin(), q_curr.end(), 0.0);
            std::fill(g_vals.begin(), g_vals.end(), 0.0);
            std::fill(c_vals.begin(), c_vals.end(), 0.0);
            EvalContext ctx{t_curr, opts_.common.temperature_k, AnalysisMode::Transient, x_curr};
            StampTarget target{f_curr, q_curr, g_vals, c_vals};
            if (auto d = plan_.evaluate_all(ctx, target); !d.ok()) return d;
            plan_.commit_all_trials();

            x_before_last = x_prev_;
            last_used_h = h;
            x_prev2_ = x_prev_;
            q_prev2_ = q_prev_;
            t_prev2_ = t_prev_;
            x_prev_ = x_curr;
            f_prev_ = f_curr;
            q_prev_ = q_curr;
            t_prev_ = t_curr;
            last_dt_ = h;
            ++steps_since_restart_;
            ++total_steps_;
            force_be = false;
        }

        TransientSample accepted_sample{t_prev_, x_prev_};
        if (has_complete_history_ && history_.size() < 200'000u) {
            history_.push_back(accepted_sample);
        }
        chunk.samples.push_back(std::move(accepted_sample));
    }

    chunk.current_time_s = t_prev_;
    chunk.power_ledger = compute_power_ledger(
        plan_, x_prev_, t_prev_, opts_.common.temperature_k, &x_before_last, last_used_h);
    out_chunk = std::move(chunk);
    return Diagnostic::success();
}

namespace {

void append_json_escaped(std::ostringstream& os, std::string_view s) {
    os << '"';
    for (char c : s) {
        if (c == '"' || c == '\\') os << '\\' << c;
        else if (c == '\n') os << "\\n";
        else if (c == '\r') os << "\\r";
        else if (c == '\t') os << "\\t";
        else os << c;
    }
    os << '"';
}

void append_double_array(std::ostringstream& os, const std::vector<double>& v) {
    os << '[';
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (i > 0u) os << ',';
        os << (std::isfinite(v[i]) ? v[i] : 0.0);
    }
    os << ']';
}

bool extract_json_number_field(std::string_view json, std::string_view key, double& out_val) {
    const std::string needle = "\"" + std::string(key) + "\"";
    std::size_t pos = json.find(needle);
    if (pos == std::string_view::npos) return false;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string_view::npos) return false;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) ++pos;
    if (pos >= json.size()) return false;
    std::size_t end = pos;
    while (end < json.size() && json[end] != ',' && json[end] != '}' && json[end] != ']' &&
           json[end] != ' ' && json[end] != '\t' && json[end] != '\r' && json[end] != '\n') {
        ++end;
    }
    try {
        std::string token(json.substr(pos, end - pos));
        std::size_t idx = 0;
        const double val = std::stod(token, &idx);
        if (idx != token.size() || !std::isfinite(val)) return false;
        out_val = val;
        return true;
    } catch (...) {
        return false;
    }
}

bool extract_json_double_array(std::string_view json, std::string_view key, std::vector<double>& out_vec) {
    out_vec.clear();
    const std::string needle = "\"" + std::string(key) + "\"";
    std::size_t pos = json.find(needle);
    if (pos == std::string_view::npos) return false;
    pos = json.find('[', pos + needle.size());
    if (pos == std::string_view::npos) return false;
    const std::size_t end_bracket = json.find(']', pos + 1u);
    if (end_bracket == std::string_view::npos) return false;
    std::size_t cur = pos + 1u;
    while (cur < end_bracket) {
        while (cur < end_bracket && (json[cur] == ' ' || json[cur] == '\t' || json[cur] == '\r' || json[cur] == '\n' || json[cur] == ',')) ++cur;
        if (cur >= end_bracket) break;
        std::size_t next = cur;
        while (next < end_bracket && json[next] != ',' && json[next] != ' ' && json[next] != '\t' && json[next] != '\r' && json[next] != '\n') ++next;
        try {
            std::string token(json.substr(cur, next - cur));
            std::size_t idx = 0;
            const double val = std::stod(token, &idx);
            if (idx != token.size() || !std::isfinite(val)) return false;
            out_vec.push_back(val);
        } catch (...) {
            return false;
        }
        cur = next;
    }
    return true;
}

bool extract_json_string_array(std::string_view json, std::string_view key, std::vector<std::string>& out_vec) {
    out_vec.clear();
    const std::string needle = "\"" + std::string(key) + "\"";
    std::size_t pos = json.find(needle);
    if (pos == std::string_view::npos) return false;
    pos = json.find('[', pos + needle.size());
    if (pos == std::string_view::npos) return false;
    const std::size_t end_bracket = json.find(']', pos + 1u);
    if (end_bracket == std::string_view::npos) return false;
    std::size_t cur = pos + 1u;
    while (cur < end_bracket) {
        while (cur < end_bracket && json[cur] != '"') ++cur;
        if (cur >= end_bracket) break;
        ++cur;
        std::string s;
        while (cur < end_bracket && json[cur] != '"') {
            if (json[cur] == '\\' && cur + 1u < end_bracket) {
                ++cur;
            }
            s.push_back(json[cur]);
            ++cur;
        }
        if (cur >= end_bracket) return false;
        ++cur;
        out_vec.push_back(std::move(s));
    }
    return true;
}

}  // namespace

Diagnostic LiveSession::save_checkpoint_json(std::string& out_json) const {
    if (!initialized_) {
        return Diagnostic::error(StatusCode::InvalidArgument, "cannot checkpoint uninitialized LiveSession");
    }
    std::ostringstream os;
    os << std::setprecision(17);
    os << "{\n";
    os << "  \"schema\": \"spice-v2.checkpoint.v1\",\n";
    os << "  \"t_prev\": " << t_prev_ << ",\n";
    os << "  \"t_prev2\": " << t_prev2_ << ",\n";
    os << "  \"last_dt\": " << last_dt_ << ",\n";
    os << "  \"steps_since_restart\": " << steps_since_restart_ << ",\n";
    os << "  \"total_steps\": " << total_steps_ << ",\n";
    os << "  \"method\": " << static_cast<int>(opts_.method) << ",\n";
    os << "  \"signals\": [";
    const auto sigs = signal_names();
    for (std::size_t i = 0; i < sigs.size(); ++i) {
        if (i > 0u) os << ',';
        append_json_escaped(os, sigs[i]);
    }
    os << "],\n";
    os << "  \"x_prev\": ";
    append_double_array(os, x_prev_);
    os << ",\n";
    os << "  \"x_prev2\": ";
    append_double_array(os, x_prev2_);
    os << ",\n";
    os << "  \"f_prev\": ";
    append_double_array(os, f_prev_);
    os << ",\n";
    os << "  \"q_prev\": ";
    append_double_array(os, q_prev_);
    os << ",\n";
    os << "  \"q_prev2\": ";
    append_double_array(os, q_prev2_);
    if (has_complete_history_ && !history_.empty()) {
        os << ",\n  \"history\": [";
        for (std::size_t i = 0; i < history_.size(); ++i) {
            if (i > 0u) os << ',';
            os << "{\"t\":" << history_[i].time_s << ",\"v\":";
            append_double_array(os, history_[i].values);
            os << '}';
        }
        os << ']';
    }
    os << "\n}\n";
    out_json = os.str();
    return Diagnostic::success();
}

Diagnostic LiveSession::load_checkpoint_json(std::string_view json) {
    if (!initialized_) {
        return Diagnostic::error(StatusCode::InvalidArgument, "initialize LiveSession before loading checkpoint");
    }
    if (json.find("\"spice-v2.checkpoint.v1\"") == std::string_view::npos) {
        return Diagnostic::error(StatusCode::InvalidArgument, "checkpoint missing schema 'spice-v2.checkpoint.v1'");
    }

    double t_prev = 0.0, t_prev2 = 0.0, last_dt = 0.0;
    double steps_restart_d = 0.0, total_steps_d = 0.0;
    if (!extract_json_number_field(json, "t_prev", t_prev) ||
        !extract_json_number_field(json, "t_prev2", t_prev2) ||
        !extract_json_number_field(json, "last_dt", last_dt) ||
        !extract_json_number_field(json, "steps_since_restart", steps_restart_d) ||
        !extract_json_number_field(json, "total_steps", total_steps_d)) {
        return Diagnostic::error(StatusCode::InvalidArgument, "checkpoint missing required scalar state fields");
    }

    std::vector<std::string> ckpt_sigs;
    std::vector<double> x1, x2, f1, q1, q2;
    if (!extract_json_string_array(json, "signals", ckpt_sigs) ||
        !extract_json_double_array(json, "x_prev", x1) ||
        !extract_json_double_array(json, "x_prev2", x2) ||
        !extract_json_double_array(json, "f_prev", f1) ||
        !extract_json_double_array(json, "q_prev", q1) ||
        !extract_json_double_array(json, "q_prev2", q2)) {
        return Diagnostic::error(StatusCode::InvalidArgument, "checkpoint missing required state vectors");
    }

    const std::size_t n_ckpt = ckpt_sigs.size();
    if (n_ckpt == 0u || x1.size() != n_ckpt || x2.size() != n_ckpt ||
        f1.size() != n_ckpt || q1.size() != n_ckpt || q2.size() != n_ckpt) {
        return Diagnostic::error(StatusCode::InvalidArgument, "checkpoint signal/vector length mismatch");
    }

    const auto cur_sigs = signal_names();
    const std::size_t dim = plan_.unknown_count();
    if (cur_sigs.size() != dim) {
        return Diagnostic::error(StatusCode::NumericalFailure, "compiled plan signal dimension mismatch");
    }

    std::unordered_map<std::string, std::size_t> ckpt_idx;
    ckpt_idx.reserve(n_ckpt);
    for (std::size_t i = 0; i < n_ckpt; ++i) {
        ckpt_idx[ckpt_sigs[i]] = i;
    }

    std::size_t matched = 0u;
    std::vector<double> nx1(dim, 0.0), nx2(dim, 0.0), nf1(dim, 0.0), nq1(dim, 0.0), nq2(dim, 0.0);
    for (std::size_t i = 0; i < dim; ++i) {
        if (auto it = ckpt_idx.find(cur_sigs[i]); it != ckpt_idx.end()) {
            const std::size_t k = it->second;
            nx1[i] = x1[k];
            nx2[i] = x2[k];
            nf1[i] = f1[k];
            nq1[i] = q1[k];
            nq2[i] = q2[k];
            ++matched;
        }
    }
    if (matched == 0u) {
        return Diagnostic::error(StatusCode::InvalidArgument, "checkpoint contains zero matching circuit unknowns");
    }

    /* Parse optional "history": [{"t":..., "v":[...]}, ...] array for continuous spectral post-processing. */
    std::vector<TransientSample> restored_history;
    bool complete_history = true;
    const std::size_t hist_key = json.find("\"history\"");
    if (hist_key != std::string_view::npos) {
        std::size_t pos = json.find('[', hist_key + 9u);
        if (pos == std::string_view::npos) {
            return Diagnostic::error(StatusCode::InvalidArgument, "checkpoint malformed history array");
        }
        ++pos;
        while (pos < json.size()) {
            while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n' || json[pos] == ',')) {
                ++pos;
            }
            if (pos >= json.size() || json[pos] == ']') break;
            if (json[pos] != '{') {
                return Diagnostic::error(StatusCode::InvalidArgument, "checkpoint history entry must be an object");
            }
            const std::size_t obj_end = json.find('}', pos + 1u);
            if (obj_end == std::string_view::npos) {
                return Diagnostic::error(StatusCode::InvalidArgument, "unterminated checkpoint history entry");
            }
            const std::string_view obj = json.substr(pos, obj_end - pos + 1u);
            double ht = 0.0;
            std::vector<double> hv;
            if (!extract_json_number_field(obj, "t", ht) || !extract_json_double_array(obj, "v", hv) || hv.size() != n_ckpt) {
                return Diagnostic::error(StatusCode::InvalidArgument, "checkpoint history entry missing/mismatched t or v");
            }
            std::vector<double> nhv(dim, 0.0);
            for (std::size_t i = 0; i < dim; ++i) {
                if (auto it = ckpt_idx.find(cur_sigs[i]); it != ckpt_idx.end()) {
                    nhv[i] = hv[it->second];
                }
            }
            restored_history.push_back(TransientSample{ht, std::move(nhv)});
            pos = obj_end + 1u;
        }
        if (restored_history.empty() && t_prev > 0.0) {
            complete_history = false;
        }
    } else if (t_prev > 0.0) {
        complete_history = false;
    }

    t_prev_ = t_prev;
    t_prev2_ = t_prev2;
    last_dt_ = last_dt;
    steps_since_restart_ = static_cast<std::size_t>(std::max(0.0, steps_restart_d));
    total_steps_ = static_cast<std::size_t>(std::max(0.0, total_steps_d));
    x_prev_ = std::move(nx1);
    x_prev2_ = std::move(nx2);
    f_prev_ = std::move(nf1);
    q_prev_ = std::move(nq1);
    q_prev2_ = std::move(nq2);
    has_complete_history_ = complete_history;
    if (complete_history) {
        history_ = !restored_history.empty()
                       ? std::move(restored_history)
                       : std::vector<TransientSample>{TransientSample{t_prev_, x_prev_}};
    } else {
        history_.clear();
    }

    // If topology matched only partially, re-evaluate F/Q cleanly at restored x_prev_ and restart multistep history.
    if (matched != dim) {
        steps_since_restart_ = 0u;
        x_prev2_ = x_prev_;
        if (auto d = evaluate_current_state(f_prev_, q_prev_); !d.ok()) {
            return d;
        }
        q_prev2_ = q_prev_;
    }

    return Diagnostic::success();
}

}  // namespace spice::analysis
