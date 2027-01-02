#include "analysis/analyses.hpp"
#include "analysis/soi_voltage_lte.hpp"
#include "analysis/gear3.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spice::analysis {

namespace {

using core::Diagnostic;
using core::StatusCode;
using dae::AnalysisMode;
using dae::EvalContext;
using dae::StampTarget;
using linalg::Complex;

// P has no displacement charge of its own. A continuous pulse confined
// to resistive contacts changes body current smoothly at a slope corner.
// Keep the normal BE restart there. A shared gate, external load or
// unclassified drive can create a current jump, so retain the finer seed.
bool only_dd_contact_pulses(const devices::CompiledPlan& plan) {
    enum class Drive { None, Pulse, Contact };
    std::vector<Drive> drives(plan.node_unknown_count + 1, Drive::None);
    for (const auto& element : plan.circuit.elements) {
        if (std::holds_alternative<core::OsdiInstanceSpec>(element)) continue;
        const auto* source = std::get_if<core::VoltageSourceSpec>(&element);
        if (!source || source->p.is_ground() == source->n.is_ground()) return false;
        if (!source->transient_waveform) continue;
        const auto* pulse = std::get_if<core::PulseWaveform>(&*source->transient_waveform);
        if (!pulse || !(pulse->rise_s > 0 && pulse->fall_s > 0) ||
            (pulse->period_s > 0 && pulse->period_s < pulse->rise_s + pulse->width_s + pulse->fall_s))
            return false;
        const auto node = source->p.is_ground() ? source->n : source->p;
        if (drives[node.value] != Drive::None) return false;
        drives[node.value] = Drive::Pulse;
    }
    for (const auto& element : plan.circuit.elements) {
        const auto* device = std::get_if<core::OsdiInstanceSpec>(&element);
        if (!device) continue;
        for (std::size_t i = 0; i < device->terminals.size(); ++i) {
            const auto node = device->terminals[i].value;
            if (drives[node] == Drive::None) continue;
            if (device->model_name != "b3soidd_resistive" || i != 4) return false;
            drives[node] = Drive::Contact;
        }
    }
    return std::find(drives.begin(), drives.end(), Drive::Contact) != drives.end() &&
           std::find(drives.begin(), drives.end(), Drive::Pulse) == drives.end();
}

// A purely resistive sine drive has no dynamic state to trigger LTE
// refinement. Use the SPICE startup ramp and implicit TSTOP/50 ceiling
// on coarse grids only. Keep explicit TMAX and other waveform policies.
bool coarse_resistive_sine(const devices::CompiledPlan& plan, const TransientOptions& opts) {
    if (opts.adaptive || opts.max_step_s != 0.0 || opts.step_s <= opts.stop_s / 50.0)
        return false;
    bool driven = false;
    for (const auto& element : plan.circuit.elements) {
        if (std::holds_alternative<core::ResistorSpec>(element)) continue;
        const auto* voltage = std::get_if<core::VoltageSourceSpec>(&element);
        const auto* current = std::get_if<core::CurrentSourceSpec>(&element);
        if (!voltage && !current) return false;
        const auto& waveform = voltage ? voltage->transient_waveform : current->transient_waveform;
        if (!waveform) continue;
        if (!std::holds_alternative<core::SineWaveform>(*waveform)) return false;
        driven = true;
    }
    return driven;
}

struct OverrideGuard {
    devices::CompiledPlan& plan;
    std::string source_id;
    ~OverrideGuard() { (void)plan.set_dc_source_override(source_id, std::nullopt); }
};

/* Check whether all elements in `plan` are covered by the standalone physical audit equations. */
bool plan_supports_dc_audit(const devices::CompiledPlan& plan, double temperature_k) noexcept {
    for (const auto& e : plan.circuit.elements) {
        if (const auto* d = std::get_if<core::DiodeSpec>(&e)) {
            if (d->rs_ohms > 0.0 || d->bv_volts > 0.0 || d->isr_amps > 0.0 || d->ikf_amps > 0.0 ||
                d->ip_amps > 0.0 || d->area != 1.0 || d->m_mult != 1.0 ||
                std::abs(temperature_k - (d->tnom_c + 273.15)) > 1.0e-9) {
                return false;
            }
        } else if (std::holds_alternative<core::BehavioralSourceSpec>(e) ||
                   std::holds_alternative<core::LaplaceSourceSpec>(e) ||
                   std::holds_alternative<core::SwitchSpec>(e) ||
                   std::holds_alternative<core::CurrentSwitchSpec>(e) ||
                   std::holds_alternative<core::TransmissionLineSpec>(e) ||
                   std::holds_alternative<core::MosfetSpec>(e) ||
                   std::holds_alternative<core::VdmosSpec>(e) ||
                   std::holds_alternative<core::BjtSpec>(e) ||
                   std::holds_alternative<core::JfetSpec>(e) ||
                   std::holds_alternative<core::IgbtSpec>(e) ||
                   std::holds_alternative<core::ThyristorSpec>(e) ||
                   std::holds_alternative<core::MesfetSpec>(e) ||
                   std::holds_alternative<core::SaturableCoreSpec>(e) ||
                   std::holds_alternative<core::OsdiInstanceSpec>(e)) {
            return false;
        }
    }
    return true;
}

bool plan_supports_linear_ac_or_tran_audit(const devices::CompiledPlan& plan) noexcept {
    if (plan.has_nonlinear) return false;
    for (const auto& e : plan.circuit.elements) {
        if (std::holds_alternative<core::MutualInductanceSpec>(e) ||
            std::holds_alternative<core::TransmissionLineSpec>(e) ||
            std::holds_alternative<core::LaplaceSourceSpec>(e)) {
            return false;
        }
    }
    return true;
}

audit::AuditReport make_unavailable_audit(const std::string& reason) {
    audit::AuditReport rep;
    rep.checks.push_back(audit::AuditCheck{
        "physical_audit", audit::CheckStatus::NotChecked, 0.0, 0.0, "", reason});
    rep.checks.push_back(audit::AuditCheck{
        "global_accuracy",
        audit::CheckStatus::NotChecked,
        0.0,
        0.0,
        "",
        "physical consistency does not bound continuous-time global error (AUDIT-005)"});
    return rep;
}

/* Solve consistent t=0 state for transient startup (OperatingPoint or UIC). */
Diagnostic compute_transient_startup(
    devices::CompiledPlan& plan,
    StartupMode mode,
    const AnalysisCommonOptions& common,
    std::vector<double>& out_x0) {
    const std::uint32_t dim = plan.unknown_count();
    if (mode == StartupMode::OperatingPoint) {
        std::unique_ptr<linalg::RealLinearSolver> solver;
        if (auto d = linalg::create_real_solver(common.backend, solver); !d.ok()) return d;
        if (auto d = solver->analyze(plan.pattern); !d.ok()) return d;

        if (plan.has_nonlinear) {
            out_x0.assign(dim, 0.0);
            solver::NewtonProblem prob{};
            prob.time_s = 0.0;
            prob.temperature_k = common.temperature_k;
            prob.mode = AnalysisMode::Transient;
            prob.alpha = 0.0;
            solver::NewtonReport nrep{};
            return solver::solve_newton(plan, *solver, prob, common.newton_options, out_x0, nrep);
        }

        std::vector<double> x_zero(dim, 0.0);
        std::vector<double> f0(dim, 0.0), q0(dim, 0.0);
        std::vector<double> g_vals(plan.pattern.nnz(), 0.0), c_vals(plan.pattern.nnz(), 0.0);
        EvalContext ctx{0.0, common.temperature_k, AnalysisMode::Transient, x_zero};
        StampTarget target{f0, q0, g_vals, c_vals};
        if (auto d = plan.evaluate_all(ctx, target); !d.ok()) return d;

        std::vector<double> rhs(dim);
        for (std::uint32_t i = 0; i < dim; ++i) rhs[i] = -f0[i];

        if (auto d = solver->factor(g_vals); !d.ok()) return d;
        out_x0.assign(dim, 0.0);
        if (auto d = solver->solve(rhs, out_x0); !d.ok()) return d;
        const double berr = linalg::real_backward_error(plan.pattern, g_vals, out_x0, rhs);
        if (berr > common.max_backward_error) {
            return Diagnostic::error(
                StatusCode::NumericalFailure, "transient operating-point startup backward error exceeded");
        }
        return Diagnostic::success();
    }

    /* UIC startup (ARCH-EQ-003): replace C with voltage source at ic_volts (default 0)
     * and L/SaturableCore with current source at ic_amps (default 0), evaluate independent sources at t=0. */
    core::Circuit uic_ckt{};
    uic_ckt.name = plan.circuit.name + "_uic_t0";
    uic_ckt.nodes = plan.circuit.nodes;

    for (const auto& elem : plan.circuit.elements) {
        if (const auto* c = std::get_if<core::CapacitorSpec>(&elem)) {
            uic_ckt.elements.push_back(core::VoltageSourceSpec{
                "__uic_c_" + c->id, c->p, c->n, c->ic_volts.value_or(0.0), {0.0, 0.0}, std::nullopt});
        } else if (const auto* l = std::get_if<core::InductorSpec>(&elem)) {
            uic_ckt.elements.push_back(core::CurrentSourceSpec{
                "__uic_l_" + l->id, l->p, l->n, l->ic_amps.value_or(0.0), {0.0, 0.0}, std::nullopt});
        } else if (const auto* sc = std::get_if<core::SaturableCoreSpec>(&elem)) {
            uic_ckt.elements.push_back(core::CurrentSourceSpec{
                "__uic_sc_" + sc->id, sc->p, sc->n, sc->ic_amps.value_or(0.0), {0.0, 0.0}, std::nullopt});
        } else if (std::holds_alternative<core::MutualInductanceSpec>(elem)) {
            /* Mutual inductance contributes only to dQ/dt, zero in t=0 algebraic UIC network. */
        } else if (const auto* v = std::get_if<core::VoltageSourceSpec>(&elem)) {
            uic_ckt.elements.push_back(core::VoltageSourceSpec{
                v->id, v->p, v->n, core::source_value_at(*v, 0.0, true), {0.0, 0.0}, std::nullopt});
        } else if (const auto* i = std::get_if<core::CurrentSourceSpec>(&elem)) {
            uic_ckt.elements.push_back(core::CurrentSourceSpec{
                i->id, i->p, i->n, core::source_value_at(*i, 0.0, true), {0.0, 0.0}, std::nullopt});
        } else {
            uic_ckt.elements.push_back(elem);
        }
    }

    devices::CompiledPlan uic_plan{};
    if (auto d = devices::compile_circuit(uic_ckt, uic_plan, std::max<std::uint64_t>(dim * 2u, 1024u));
        !d.ok()) {
        return d;
    }

    AnalysisCommonOptions uic_opts = common;
    uic_opts.enable_audits = false;
    OpResult uic_op{};
    if (auto d = run_op(uic_plan, uic_opts, uic_op); !d.ok()) return d;

    out_x0.assign(dim, 0.0);
    for (std::size_t i = 0; i < plan.node_unknown_count && i < uic_op.values.size(); ++i) {
        out_x0[i] = uic_op.values[i];
    }
    for (const auto& elem : plan.circuit.elements) {
        if (const auto* l = std::get_if<core::InductorSpec>(&elem)) {
            out_x0[plan.branch_unknowns.at(l->id).value] = l->ic_amps.value_or(0.0);
        } else if (const auto* sc = std::get_if<core::SaturableCoreSpec>(&elem)) {
            out_x0[plan.branch_unknowns.at(sc->id).value] = sc->ic_amps.value_or(0.0);
        } else if (std::holds_alternative<core::VoltageSourceSpec>(elem) ||
                   std::holds_alternative<core::VcvsSpec>(elem) ||
                   std::holds_alternative<core::CcvsSpec>(elem)) {
            const auto& id = core::element_id(elem);
            out_x0[plan.branch_unknowns.at(id).value] = uic_op.values[uic_plan.branch_unknowns.at(id).value];
        } else if (const auto* b = std::get_if<core::BehavioralSourceSpec>(&elem); b != nullptr && b->is_voltage) {
            out_x0[plan.branch_unknowns.at(b->id).value] =
                uic_op.values[uic_plan.branch_unknowns.at(b->id).value];
        }
    }
    return Diagnostic::success();
}

}  // namespace

Diagnostic run_op(
    devices::CompiledPlan& plan,
    const AnalysisCommonOptions& opts,
    OpResult& out_result) {
    const std::uint32_t dim = plan.unknown_count();

    std::unique_ptr<linalg::RealLinearSolver> solver;
    if (auto d = linalg::create_real_solver(opts.backend, solver); !d.ok()) return d;
    if (auto d = solver->analyze(plan.pattern); !d.ok()) return d;

    OpResult res{};
    res.backend_name = solver->name();

    if (plan.has_nonlinear) {
        std::vector<double> x(dim, 0.0);
        solver::NewtonProblem prob{};
        prob.time_s = 0.0;
        prob.temperature_k = opts.temperature_k;
        prob.mode = AnalysisMode::OperatingPoint;
        prob.alpha = 0.0;
        solver::NewtonReport nrep{};
        if (auto d = solver::solve_newton(plan, *solver, prob, opts.newton_options, x, nrep); !d.ok()) {
            return d;
        }
        res.values = std::move(x);
        res.backward_error = nrep.worst_backward_error;
        res.newton = nrep;
        res.solver_stats = solver->stats();
    } else {
        std::vector<double> x_zero(dim, 0.0);
        std::vector<double> f0(dim, 0.0), q0(dim, 0.0);
        std::vector<double> g_vals(plan.pattern.nnz(), 0.0), c_vals(plan.pattern.nnz(), 0.0);
        EvalContext ctx{0.0, opts.temperature_k, AnalysisMode::OperatingPoint, x_zero};
        StampTarget target{f0, q0, g_vals, c_vals};
        if (auto d = plan.evaluate_all(ctx, target); !d.ok()) return d;

        std::vector<double> rhs(dim);
        for (std::uint32_t i = 0; i < dim; ++i) rhs[i] = -f0[i];

        if (auto d = solver->factor(g_vals); !d.ok()) return d;
        std::vector<double> x(dim, 0.0);
        if (auto d = solver->solve(rhs, x); !d.ok()) return d;

        const double berr = linalg::real_backward_error(plan.pattern, g_vals, x, rhs);
        if (berr > opts.max_backward_error) {
            return Diagnostic::error(
                StatusCode::NumericalFailure, "DC operating-point backward error exceeded tolerance");
        }
        res.values = std::move(x);
        res.backward_error = berr;
        res.solver_stats = solver->stats();
    }

    if (opts.enable_audits) {
        if (plan_supports_dc_audit(plan, opts.temperature_k)) {
            auto report = audit::audit_dc(plan, res.values, opts.audit_options);
            if (report.any_failed()) {
                return Diagnostic::error(StatusCode::NumericalFailure, "independent DC physical audit failed");
            }
            res.audit = std::move(report);
        } else {
            res.audit = make_unavailable_audit(
                "extended nonlinear, OSDI, or behavioral devices excluded from standalone DC physical audit");
        }
    }

    out_result = std::move(res);
    return Diagnostic::success();
}

Diagnostic run_dc_sweep(
    devices::CompiledPlan& plan,
    const DcSweepOptions& opts,
    DcSweepResult& out_result) {
    std::vector<double> sweep_vals;
    if (!opts.explicit_values.empty()) {
        if (opts.explicit_values.size() > opts.max_points) {
            return Diagnostic::error(StatusCode::ResourceExhausted, "DC sweep exceeds max_points budget");
        }
        for (double v : opts.explicit_values) {
            if (!std::isfinite(v)) {
                return Diagnostic::error(StatusCode::InvalidArgument, "nonfinite explicit DC sweep value");
            }
        }
        sweep_vals = opts.explicit_values;
    } else {
        if (!std::isfinite(opts.start) || !std::isfinite(opts.stop) || !std::isfinite(opts.step) ||
            opts.step == 0.0) {
            return Diagnostic::error(StatusCode::InvalidArgument, "invalid DC sweep bounds or step");
        }
        const double span = opts.stop - opts.start;
        if ((span > 0.0 && opts.step < 0.0) || (span < 0.0 && opts.step > 0.0)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "DC sweep step sign disagrees with range");
        }
        const double approx_steps = std::abs(span / opts.step);
        if (!std::isfinite(approx_steps) || approx_steps + 1.0 > static_cast<double>(opts.max_points)) {
            return Diagnostic::error(StatusCode::ResourceExhausted, "DC sweep exceeds max_points budget");
        }
        const std::size_t n_pts = static_cast<std::size_t>(std::floor(approx_steps + 1.0e-12)) + 1u;
        sweep_vals.reserve(n_pts);
        for (std::size_t k = 0; k < n_pts; ++k) {
            double v = opts.start + static_cast<double>(k) * opts.step;
            if ((opts.step > 0.0 && v > opts.stop) || (opts.step < 0.0 && v < opts.stop)) v = opts.stop;
            sweep_vals.push_back(v);
        }
    }

    if (auto d = plan.set_dc_source_override(opts.source_id, sweep_vals.front()); !d.ok()) return d;
    OverrideGuard guard{plan, opts.source_id};

    const std::uint32_t dim = plan.unknown_count();
    std::unique_ptr<linalg::RealLinearSolver> solver;
    if (auto d = linalg::create_real_solver(opts.common.backend, solver); !d.ok()) return d;
    if (auto d = solver->analyze(plan.pattern); !d.ok()) return d;

    DcSweepResult res{};
    res.backend_name = solver->name();
    res.points.reserve(sweep_vals.size());

    if (plan.has_nonlinear) {
        std::vector<double> x_guess(dim, 0.0);
        for (double v : sweep_vals) {
            if (auto d = plan.set_dc_source_override(opts.source_id, v); !d.ok()) return d;

            solver::NewtonProblem prob{};
            prob.time_s = 0.0;
            prob.temperature_k = opts.common.temperature_k;
            prob.mode = AnalysisMode::DcSweep;
            prob.alpha = 0.0;
            solver::NewtonReport nrep{};
            if (auto d = solver::solve_newton(plan, *solver, prob, opts.common.newton_options, x_guess, nrep);
                !d.ok()) {
                return d;
            }
            res.worst_backward_error = std::max(res.worst_backward_error, nrep.worst_backward_error);
            res.points.push_back(DcSweepPoint{v, x_guess});
        }
    } else {
        std::vector<double> x_zero(dim, 0.0);
        std::vector<double> f0(dim, 0.0), q0(dim, 0.0);
        std::vector<double> g_vals(plan.pattern.nnz(), 0.0), c_vals(plan.pattern.nnz(), 0.0);
        EvalContext ctx{0.0, opts.common.temperature_k, AnalysisMode::DcSweep, x_zero};
        StampTarget target{f0, q0, g_vals, c_vals};
        if (auto d = plan.evaluate_all(ctx, target); !d.ok()) return d;
        if (auto d = solver->factor(g_vals); !d.ok()) return d;

        std::vector<double> rhs(dim);
        for (double v : sweep_vals) {
            if (auto d = plan.set_dc_source_override(opts.source_id, v); !d.ok()) return d;
            if (auto d = plan.evaluate_all(ctx, target); !d.ok()) return d;
            for (std::uint32_t i = 0; i < dim; ++i) rhs[i] = -f0[i];

            std::vector<double> x(dim, 0.0);
            if (auto d = solver->solve(rhs, x); !d.ok()) return d;
            const double berr = linalg::real_backward_error(plan.pattern, g_vals, x, rhs);
            if (berr > opts.common.max_backward_error) {
                return Diagnostic::error(
                    StatusCode::NumericalFailure, "DC sweep backward error exceeded tolerance");
            }
            res.worst_backward_error = std::max(res.worst_backward_error, berr);
            res.points.push_back(DcSweepPoint{v, std::move(x)});
        }
    }

    res.solver_stats = solver->stats();
    out_result = std::move(res);
    return Diagnostic::success();
}

Diagnostic run_ac(
    devices::CompiledPlan& plan,
    const AcOptions& opts,
    AcResult& out_result) {
    if (opts.frequencies_hz.empty()) {
        return Diagnostic::error(StatusCode::InvalidArgument, "AC requires at least one frequency");
    }
    for (double f : opts.frequencies_hz) {
        if (!std::isfinite(f) || f < 0.0) {
            return Diagnostic::error(StatusCode::InvalidArgument, "AC frequencies must be finite and >= 0");
        }
    }

    const std::uint32_t dim = plan.unknown_count();
    std::vector<double> x_op(dim, 0.0);

    /* For nonlinear circuits, compute the DC operating point first and linearize G(x_op), C(x_op). */
    if (plan.has_nonlinear) {
        AnalysisCommonOptions op_opts = opts.common;
        op_opts.enable_audits = false;
        OpResult op{};
        if (auto d = run_op(plan, op_opts, op); !d.ok()) return d;
        x_op = std::move(op.values);
    }

    std::vector<double> f0(dim, 0.0), q0(dim, 0.0);
    std::vector<double> g_vals(plan.pattern.nnz(), 0.0), c_vals(plan.pattern.nnz(), 0.0);
    EvalContext ctx{0.0, opts.common.temperature_k, AnalysisMode::AcLinearize, x_op};
    StampTarget target{f0, q0, g_vals, c_vals};
    if (auto d = plan.evaluate_all(ctx, target); !d.ok()) return d;

    std::vector<Complex> rhs(dim);
    plan.fill_ac_rhs(rhs);

    std::unique_ptr<linalg::ComplexLinearSolver> solver;
    if (auto d = linalg::create_complex_solver(opts.common.backend, solver); !d.ok()) return d;
    if (auto d = solver->analyze(plan.pattern); !d.ok()) return d;

    AcResult res{};
    res.backend_name = solver->name();
    res.operating_point = std::move(x_op);
    res.points.reserve(opts.frequencies_hz.size());

    std::vector<Complex> a_vals(plan.pattern.nnz());
    const bool can_audit_ac = plan_supports_linear_ac_or_tran_audit(plan);
    audit::AuditReport merged_audit{};

    for (double freq_hz : opts.frequencies_hz) {
        const double omega = 2.0 * std::numbers::pi * freq_hz;
        for (std::size_t k = 0; k < a_vals.size(); ++k) {
            a_vals[k] = Complex{g_vals[k], omega * c_vals[k]};
        }
        plan.overwrite_frequency_dependent_ac(omega, a_vals);
        if (auto d = solver->factor(a_vals); !d.ok()) return d;

        std::vector<Complex> x(dim);
        if (auto d = solver->solve(rhs, x); !d.ok()) return d;

        const double berr = linalg::complex_backward_error(plan.pattern, a_vals, x, rhs);
        if (berr > opts.common.max_backward_error) {
            return Diagnostic::error(
                StatusCode::NumericalFailure, "AC complex backward error exceeded tolerance");
        }
        res.worst_backward_error = std::max(res.worst_backward_error, berr);

        if (opts.common.enable_audits && can_audit_ac) {
            auto pt_audit = audit::audit_ac(plan, x, freq_hz, opts.common.audit_options);
            if (pt_audit.any_failed()) {
                return Diagnostic::error(StatusCode::NumericalFailure, "independent AC physical audit failed");
            }
            merged_audit.merge_worst(pt_audit);
        }
        res.points.push_back(AcPoint{freq_hz, std::move(x)});
    }

    res.solver_stats = solver->stats();
    if (opts.common.enable_audits) {
        res.audit = can_audit_ac
                        ? std::move(merged_audit)
                        : make_unavailable_audit(
                              "nonlinear/coupled small-signal AC excluded from standalone linear AC audit");
    }
    out_result = std::move(res);
    return Diagnostic::success();
}

Diagnostic run_transient(
    devices::CompiledPlan& plan,
    const TransientOptions& opts,
    TransientResult& out_result,
    TransientSink* sink) {
    if (!std::isfinite(opts.step_s) || opts.step_s <= 0.0 ||
        !std::isfinite(opts.stop_s) || opts.stop_s <= 0.0) {
        return Diagnostic::error(
            StatusCode::InvalidArgument, "transient step_s and stop_s must be finite and positive");
    }
    if (!std::isfinite(opts.min_step_s) || opts.min_step_s <= 0.0 ||
        !std::isfinite(opts.max_step_s) || opts.max_step_s < 0.0) {
        return Diagnostic::error(StatusCode::InvalidArgument, "invalid transient step bounds");
    }
    if (opts.adaptive) {
        if (!std::isfinite(opts.lte_reltol) || opts.lte_reltol <= 0.0 ||
            !std::isfinite(opts.lte_abstol) || opts.lte_abstol <= 0.0 ||
            !std::isfinite(opts.lte_current_abstol) || opts.lte_current_abstol <= 0.0) {
            return Diagnostic::error(
                StatusCode::InvalidArgument, "invalid adaptive transient LTE or step bounds");
        }
    }

    // Validate mode and provider eligibility before changing trial history.
    const bool soi_trap = plan.has_osdi && !opts.adaptive &&
        opts.method == IntegrationMethod::Trapezoidal &&
        std::any_of(plan.circuit.elements.begin(), plan.circuit.elements.end(), [](const auto& e) {
            const auto* device = std::get_if<core::OsdiInstanceSpec>(&e);
            return device && device->model_name.starts_with("b3soi");
        });
    if (opts.soi_local_bypass && (!opts.autonomous_soi || plan.parallel_batch))
        return Diagnostic::error(StatusCode::InvalidArgument, "local SOI bypass requires serial autonomous SOI");
    if (opts.soi_certify && !opts.autonomous_soi)
        return Diagnostic::error(StatusCode::InvalidArgument, "SOI certification requires autonomous SOI");
    if (opts.soi_warm_start && !opts.autonomous_soi)
        return Diagnostic::error(StatusCode::InvalidArgument, "SOI warm start requires autonomous SOI");
    if (opts.autonomous_soi && (!opts.reuse_soi_stamps || !opts.bypass_soi_devices || opts.predict_soi_devices))
        return Diagnostic::error(StatusCode::InvalidArgument, "autonomous SOI needs exact stamp reuse without prediction");
    if ((opts.reuse_soi_stamps || opts.bypass_soi_devices || opts.predict_soi_devices) &&
        (!soi_trap || plan.has_stateful_osdi ||
         std::any_of(plan.circuit.elements.begin(), plan.circuit.elements.end(), [](const auto& e) {
             const auto* device = std::get_if<core::OsdiInstanceSpec>(&e);
             return device && !device->model_name.starts_with("b3soi");
         })))
        return Diagnostic::error(StatusCode::InvalidArgument,
                                 "stamp reuse requires stateless B3SOI trap without --adaptive or other OSDI models");
    solver::ConvergedStamps stamps;
    solver::NewtonScratch workspace;
    // The final Newton probe has the same time, temperature, source scale
    // and bias as the accepted state. Only these native stamps ignore the
    // iteration and probe flags. Keep unknown and stateful devices opt-out.
    const bool native_stamps = plan.has_nonlinear && !plan.has_osdi &&
        std::all_of(plan.circuit.elements.begin(), plan.circuit.elements.end(), [](const auto& e) {
            return std::holds_alternative<core::DiodeSpec>(e) ||
                   // Switch probes derive trial state solely from accepted hysteresis
                   // and the final bias. Commit and rollback remain per device.
                   std::holds_alternative<core::SwitchSpec>(e) ||
                   std::holds_alternative<core::ResistorSpec>(e) ||
                   std::holds_alternative<core::CapacitorSpec>(e) ||
                   std::holds_alternative<core::InductorSpec>(e) ||
                   std::holds_alternative<core::VoltageSourceSpec>(e) ||
                   std::holds_alternative<core::CurrentSourceSpec>(e);
        });
    if (opts.soi_gear3 && (!opts.soi_step_control || opts.soi_charge_lte))
        return Diagnostic::error(StatusCode::InvalidArgument, "SOI Gear3 requires guarded SOI step control");
    if (opts.soi_body_forecast && (!opts.soi_step_control || opts.soi_charge_lte || opts.soi_forecast))
        return Diagnostic::error(StatusCode::InvalidArgument, "body forecast requires exclusive guarded SOI control");
    if (opts.soi_forecast && (!opts.soi_step_control || opts.soi_charge_lte))
        return Diagnostic::error(StatusCode::InvalidArgument, "SOI forecast requires guarded SOI step control");
    if (opts.soi_step_control && (!soi_trap || opts.soi_filter || opts.soi_recovery || opts.soi_pi ||
        opts.limit_soi_growth || opts.soi_retry_growth || opts.soi_contact_lte))
        return Diagnostic::error(StatusCode::InvalidArgument, "SOI step control requires unfiltered SOI trap");
    if (opts.soi_filter && (!soi_trap || opts.soi_pi || opts.limit_soi_growth || opts.soi_recovery ||
                            opts.soi_retry_growth || opts.soi_contact_lte || opts.soi_charge_lte))
        return Diagnostic::error(StatusCode::InvalidArgument, "SOI filter requires ordinary SOI trap control");
    if (opts.soi_recovery && (!soi_trap || opts.soi_pi || opts.limit_soi_growth ||
                              opts.soi_retry_growth || opts.soi_contact_lte || opts.soi_charge_lte))
        return Diagnostic::error(StatusCode::InvalidArgument, "SOI recovery requires B3SOI trap without other step controls");
    if (opts.soi_charge_lte && (!soi_trap || opts.soi_pi || opts.limit_soi_growth ||
                                opts.soi_retry_growth || opts.soi_contact_lte))
        return Diagnostic::error(StatusCode::InvalidArgument,
                                 "SOI charge LTE requires B3SOI trap without other step controls");
    if (opts.soi_retry_growth && (!soi_trap || opts.soi_pi || opts.limit_soi_growth))
        return Diagnostic::error(StatusCode::InvalidArgument, "SOI retry growth requires SOI trap without other growth controls");
    if (opts.soi_pi && (!soi_trap || opts.limit_soi_growth))
        return Diagnostic::error(StatusCode::InvalidArgument,
                                 "SOI PI requires B3SOI trap without adaptive or fixed growth controls");
    if (opts.limit_soi_growth && !soi_trap)
        return Diagnostic::error(StatusCode::InvalidArgument, "SOI growth control requires B3SOI trap without --adaptive");
    if (soi_trap && (!std::isfinite(opts.lte_reltol) || opts.lte_reltol <= 0.0 ||
                     !std::isfinite(opts.lte_abstol) || opts.lte_abstol <= 0.0))
        return Diagnostic::error(StatusCode::InvalidArgument, "invalid SOI voltage tolerances");

    plan.resolve_pulse_timing(opts.step_s, opts.stop_s);
    // A resistive DD contact separates the charge-storing body from P.
    // At a source corner, sample the new displacement current at startup
    // resolution before growing the step. Never enlarge a tighter proposal.
    const bool has_dd_contact = soi_trap &&
        std::any_of(plan.circuit.elements.begin(), plan.circuit.elements.end(), [](const auto& e) {
            const auto* device = std::get_if<core::OsdiInstanceSpec>(&e);
            return device && device->model_name == "b3soidd_resistive";
        });
    const bool contact_only = has_dd_contact && only_dd_contact_pulses(plan);
    const bool resolve_contact = has_dd_contact && !contact_only;
    // ARCH-QUAL-055. For a purely resistive contact, the P row gives
    // dI/dV directly. Retain only the accepted derivatives at that row.
    struct ContactTerm { std::size_t col, slot; double accepted; };
    struct Contact { std::size_t branch; double sign; std::vector<ContactTerm> terms; };
    std::vector<Contact> contact_currents;
    if (opts.soi_contact_lte) {
        if (!contact_only || !std::isfinite(opts.lte_current_abstol) || opts.lte_current_abstol <= 0)
            return Diagnostic::error(StatusCode::InvalidArgument,
                "contact LTE requires resistive DD contact-only pulses, trap and positive current tolerance");
        // Classification above ensures every transient voltage source drives
        // only contact pins. Read its signed MNA current, independent of orientation.
        for (const auto& element : plan.circuit.elements) {
            const auto* source = std::get_if<core::VoltageSourceSpec>(&element);
            if (!source || !source->transient_waveform) continue;
            const auto branch = plan.branch_unknowns.find(source->id);
            if (branch == plan.branch_unknowns.end())
                return Diagnostic::error(StatusCode::InvalidArgument, "missing contact source current");
            const bool reversed = source->p.is_ground();
            const auto row = (reversed ? source->n : source->p).value - 1;
            Contact contact{branch->second.value, reversed ? 1.0 : -1.0, {}};
            for (std::size_t col = 0; col < plan.node_unknown_count; ++col) {
                for (auto slot = plan.pattern.col_ptr[col]; slot < plan.pattern.col_ptr[col + 1]; ++slot)
                    if (plan.pattern.row_idx[slot] == row) contact.terms.push_back({col, slot, 0.0});
            }
            contact_currents.push_back(std::move(contact));
        }
    }
    plan.reset_transient_history();
    // TMAX limits integration, never the nominal PULSE defaults. Only
    // adaptive runs may grow beyond the requested nominal interval.
    const bool sine_grid = coarse_resistive_sine(plan, opts);
    const double max_step = sine_grid ? opts.stop_s / 50.0 : opts.max_step_s == 0.0 ? opts.step_s :
        (opts.adaptive ? opts.max_step_s : std::min(opts.step_s, opts.max_step_s));
    const double min_step = std::min(opts.min_step_s, max_step);
    // A one-second scale floor can swallow a complete sub-picosecond analysis.
    const double eps = 1.0e-12 * opts.stop_s;
    std::vector<double> breakpoints = plan.collect_breakpoints(0.0, opts.stop_s);

    const std::uint32_t dim = plan.unknown_count();
    std::vector<double> x_prev;
    if (auto d = compute_transient_startup(plan, opts.startup, opts.common, x_prev); !d.ok()) {
        return d;
    }

    bool inferred_body_charge = false;
    std::vector<double> f_prev(dim, 0.0), q_prev(dim, 0.0);
    std::vector<double> g_vals(plan.pattern.nnz(), 0.0), c_vals(plan.pattern.nnz(), 0.0);
    {
        EvalContext ctx0{0.0, opts.common.temperature_k, AnalysisMode::Transient, x_prev};
        StampTarget target0{f_prev, q_prev, g_vals, c_vals};
        if (auto d = plan.evaluate_all(ctx0, target0); !d.ok()) return d;
        // The local charge rows exist only after evaluation. Validate
        // before committing the trial or emitting the time-zero sample.
        // Four distinct rows reduced to three imply body reconstruction.
        inferred_body_charge = soi_trap && opts.soi_local_bypass &&
            std::any_of(plan.devices.begin(), plan.devices.end(), [](const auto& device) {
                return device->trial_charges().size() == 4 && device->trial_charges(true).size() == 3;
            });
        if (opts.soi_forecast && inferred_body_charge) {
            plan.rollback_all_trials();
            return Diagnostic::error(StatusCode::InvalidArgument, "SOI forecast conflicts with reconstructed-body bypass");
        }
        plan.commit_all_trials();
    }

    std::unique_ptr<linalg::RealLinearSolver> solver;
    if (auto d = linalg::create_real_solver(opts.common.backend, solver); !d.ok()) return d;
    if (auto d = solver->analyze(plan.pattern); !d.ok()) return d;

    TransientResult res{};
    res.backend_name = solver->name();
    if (sink) {
        if (auto d = sink->accept(0.0, x_prev); !d.ok()) return d;
    } else res.samples.push_back(TransientSample{0.0, x_prev});

    const bool can_audit_tran =
        plan_supports_linear_ac_or_tran_audit(plan) && opts.method != IntegrationMethod::Bdf2;
    audit::AuditReport merged_audit{};

    /* Multi-step state history for BDF2 and Lagrange predictor/LTE estimation. */
    std::vector<double> x_prev2(dim, 0.0), x_prev3(dim, 0.0);
    std::vector<double> q_prev2(dim, 0.0);
    double t_prev = 0.0;
    double t_prev2 = 0.0;
    double t_prev3 = 0.0;
    const bool gear = opts.soi_gear3;
    std::vector<double> q_prev3(gear ? dim : 0), x_prev4(gear ? dim : 0);
    double t_prev4 = 0.0;
    unsigned smooth = 0;
    std::size_t steps_since_restart = 0;

    std::vector<double> x_curr(dim, 0.0), x_pred(dim, 0.0);
    std::vector<double> f_curr(dim, 0.0), q_curr(dim, 0.0);
    std::vector<double> history(dim, 0.0);

    /* Linear fast-path scratch buffers (reuses LU factorization whenever alpha matches). */
    std::vector<double> x_zero(dim, 0.0);
    std::vector<double> f0(dim, 0.0), q0(dim, 0.0);
    std::vector<double> a_vals(plan.pattern.nnz(), 0.0);
    std::vector<double> rhs(dim, 0.0);
    bool has_factor = false;
    double factored_alpha = 0.0;

    // Linear source segments have known endpoints. Nonlinear devices can
    // switch inside them, invalidating a smooth chord estimate across the event.
    // Keep their existing multistep LTE policy until event localization is available.
    const bool control_chords = opts.adaptive && !plan.has_nonlinear;
    // Incremental Meyer charge integrates endpoint capacitances along the
    // voltage path. Resolve that path even on a coarse requested output grid.
    const bool resolve_charge = !opts.adaptive && opts.method == IntegrationMethod::Trapezoidal &&
        std::any_of(plan.circuit.elements.begin(), plan.circuit.elements.end(), [](const auto& element) {
            const auto* mos = std::get_if<core::MosfetSpec>(&element);
            return mos && mos->level == 6;
        });
    // An omitted PULSE rise defaults to the nominal interval. For linear
    // RC decks this otherwise samples only the two ends of the entire ramp.
    // Estimate error per capacitor: nodal charge can cancel at junctions.
    std::vector<const core::CapacitorSpec*> caps;
    bool implicit_edge = false;
    if (!opts.adaptive && !plan.has_nonlinear && opts.method == IntegrationMethod::Trapezoidal &&
        opts.startup == StartupMode::OperatingPoint) {
        auto implicit_pulse = [](const auto& source) {
            if (!source.transient_waveform) return false;
            const auto* pulse = std::get_if<core::PulseWaveform>(&*source.transient_waveform);
            return pulse && !pulse->xyce_defaults && pulse->supplied_fields < 4;
        };
        for (const auto& el : plan.circuit.elements) {
            if (auto cap = std::get_if<core::CapacitorSpec>(&el)) caps.push_back(cap);
            else if (auto vs = std::get_if<core::VoltageSourceSpec>(&el)) implicit_edge |= implicit_pulse(*vs);
            else if (auto cs = std::get_if<core::CurrentSourceSpec>(&el)) implicit_edge |= implicit_pulse(*cs);
            else if (!std::holds_alternative<core::ResistorSpec>(el)) {
                caps.clear();
                break;
            }
        }
    }
    const bool charge_control = implicit_edge && !caps.empty();
    double h_desired = std::min(opts.step_s, max_step);
    // Charge-sensitive compact models need a short startup interval and
    // bounded growth after each source corner, even on the default grid.
    // Keep the accepted displacement current separately from the static
    // residual. In particular, a diagnostic equation with zero charge must
    // not inherit a small Newton residual as alternating trapezoidal history.
    std::vector<double> displacement(soi_trap ? dim : 0, 0.0);
    // Sample each device before circuit-wide cancellation. The integrator
    // owns the three accepted charge levels; rejected evaluations never
    // modify them. Per-instance charges are independent of M multiplicity.
    struct ChargeHistory {
        const dae::Device* device;
        std::vector<double> last, older, oldest, current;
    };
    std::vector<ChargeHistory> histories;
    if (soi_trap) {
        for (const auto& device : plan.devices) {
            const auto q = device->trial_charges(opts.soi_step_control);
            if (!q.empty()) {
                std::vector<double> seed(q.begin(), q.end());
                histories.push_back({device.get(), seed, seed, seed, std::vector<double>(q.size())});
            }
        }
    }
    // External capacitive loads also store charge, independently of
    // the compact model. Include them in the same local error budget.
    if (soi_trap) {
        for (const auto& el : plan.circuit.elements)
            if (auto cap = std::get_if<core::CapacitorSpec>(&el)) caps.push_back(cap);
    }
    // The charge floor can hide fast switching on lightly loaded nodes.
    // Scale voltage error with the accepted peak on each node so a
    // zero crossing cannot collapse the relative error budget.
    std::vector<double> voltage_peak(soi_trap ? plan.node_unknown_count : 0);
    if (opts.profile && !opts.soi_charge_lte) res.voltage_limits.resize(voltage_peak.size());
    for (std::size_t i = 0; i < voltage_peak.size(); ++i)
        voltage_peak[i] = std::abs(x_prev[i]);
    const bool restart_grid = charge_control || soi_trap || sine_grid;
    if (restart_grid) h_desired = std::min(h_desired, opts.stop_s / 100.0) / 100.0;
    const double startup_step = h_desired;
    std::size_t bp_idx = 0;
    // ARCH-QUAL-089. Limit reversal cancellation to the guarded path
    // with reconstructed body charge. With directly measured storage
    // the same discount degraded refined phase, so retain the raw defect.
    const bool track_reversals = opts.soi_recovery ||
        (opts.soi_step_control && inferred_body_charge && !opts.soi_charge_lte);
    // For direct storage use same-sign trends to anticipate rising
    // voltage error. A forecast only affects the next interval.
    // Build the mask once from device metadata. A reconstructed body
    // has no voltage row and leaves the guarded trajectory unchanged.
    std::vector<unsigned char> body;
    if (opts.soi_body_forecast) {
        body.resize(voltage_peak.size());
        for (const auto& device : plan.devices)
            if (const auto row = device->soi_body_voltage(); row && row->value < body.size())
                body[row->value] = 1;
    }
    const bool forecast = opts.soi_forecast || std::find(body.begin(), body.end(), 1) != body.end();
    const bool track_defect = track_reversals || forecast;
    // Only a successful ordinary trap step can publish the signed defect.
    // Keep trials separate so an LTE retry cannot cancel against itself.
    std::vector<double> previous_lte(track_defect ? voltage_peak.size() : 0);
    std::vector<double> trial_lte(previous_lte.size());
    bool have_defect = false;
    unsigned trap_history = 0; // Contiguous accepted trap intervals, saturated at two.
    unsigned recovery_steps = 0;
    bool trap_ready = false;
    bool force_be_retry = false;
    double prior_voltage_limit = 0.0; // Seconds. Only committed estimates enter the filter.
    double prior_voltage_ratio = 0.0; // Zero means no accepted trap estimate since restart.

    while (t_prev + eps < opts.stop_s) {
        // Prime stride avoids phase lock with power-of-two writer batches.
        auto* sample = opts.profile && opts.profile->attempts++ % 997 == 0 ? opts.profile : nullptr;
        if (sample) ++sample->sampled;
        solver::SampleTimer step_timer(sample, &solver::TransientProfile::step_ns);
        if (res.accepted_steps + res.rejected_steps >= opts.max_steps) {
            return Diagnostic::error(StatusCode::ResourceExhausted, "transient exceeded max_steps budget");
        }

        while (bp_idx < breakpoints.size() && breakpoints[bp_idx] <= t_prev + eps) {
            ++bp_idx;
        }
        const double next_bp =
            (bp_idx < breakpoints.size()) ? breakpoints[bp_idx] : opts.stop_s;
        const double target_t = std::min(next_bp, opts.stop_s);
        const bool target_is_bp = (bp_idx < breakpoints.size() && next_bp < opts.stop_s - eps);

        double h = std::clamp(h_desired, min_step, max_step);
        // No predictor exists on the first interval after startup or an edge.
        // Reserve room to observe curvature before traversing the whole ramp.
        if (control_chords && steps_since_restart == 0u) {
            const double span = std::min({opts.step_s, max_step, target_t - t_prev});
            h = std::min(h, std::max(min_step, span * opts.lte_reltol));
        }
        // Resolve the right-hand current after the DC operating point.
        // Limit growth after the BE seed. A jump straight to the nominal
        // interval aliases fast displacement currents and excites trap ringing.
        // Keep the first nominal sample and shorten again at source edges.
        if (plan.has_nonlinear && !soi_trap && opts.method == IntegrationMethod::Trapezoidal) {
            if (t_prev == 0.0 || (resolve_charge && steps_since_restart == 0u)) {
                const double span = std::min(h, target_t - t_prev);
                if (span >= 2.0 * min_step) h = std::max(min_step, span / (resolve_charge ? 100.0 : 128.0));
            } else if (!opts.adaptive) {
                if (resolve_charge) {
                    const double previous = t_prev - t_prev2;
                    h = std::min(h, (steps_since_restart == 1u ? 1.0 : 2.0) * previous);
                }
                if (t_prev < opts.step_s && opts.step_s - t_prev >= min_step)
                    h = std::min(h, opts.step_s - t_prev);
            }
        }
        // A source corner can jump the displacement current. Resolve its right
        // limit before taking a full step. The BE seed and four BDF2 steps
        // (1,1,2,4,8 sixteenths) land back on the nominal grid with ratios <= 2.
        if (plan.has_nonlinear && !opts.adaptive && opts.method == IntegrationMethod::Bdf2 &&
            bp_idx > 0u && steps_since_restart < 5u && max_step / 16.0 >= min_step) {
            const unsigned shift = steps_since_restart == 0u ? 0u : static_cast<unsigned>(steps_since_restart - 1u);
            h = std::min(h, (max_step / 16.0) * static_cast<double>(1u << shift));
        }
        // Avoid a tiny last interval and an ill-conditioned history ratio
        // by sharing the remaining span between the last two steps.
        if (restart_grid && t_prev + h < target_t - eps &&
            (opts.soi_step_control && target_is_bp
                ? detail::split_event(target_t - t_prev, h, min_step)
                : t_prev + 1.9 * h > target_t && target_t - t_prev >= 2.0 * min_step))
            h = 0.5 * (target_t - t_prev);
        bool truncated_to_target = false;
        bool hit_breakpoint = false;
        if (t_prev + h >= target_t - eps) {
            const double rem = target_t - t_prev;
            if (std::abs(rem - h) > 1.0e-9 * h) {
                h = rem;
                truncated_to_target = true;
            }
            hit_breakpoint = target_is_bp;
        }
        if (h <= 0.0) {
            break;
        }
        const double t_curr = (t_prev + h >= target_t - eps) ? target_t : (t_prev + h);

        /* Compute integration formula coefficients: F(x_n, t_n) + alpha * Q(x_n, t_n) + history = 0. */
        double alpha = 0.0;
        const bool use_be_step =
            // DC history contains no displacement current. A trapezoidal
            // restart would double the first ramp current, then alternate it
            // with zero. Seed nonlinear charge history after startup and edges.
            (restart_grid && (res.accepted_steps < 2 || steps_since_restart == 0)) ||
            (opts.soi_step_control && !trap_ready) || force_be_retry || (plan.has_nonlinear && steps_since_restart == 0u) ||
            (opts.method == IntegrationMethod::BackwardEuler) ||
            (opts.method == IntegrationMethod::Bdf2 && steps_since_restart == 0u);
        const bool use_bdf2_step =
            !use_be_step && (opts.method == IntegrationMethod::Bdf2 && steps_since_restart >= 1u);

        // ARCH-QUAL-091. Use Gear3 only on a sharp contraction. This
        // avoids extrapolating a cubic across growing, poorly resolved
        // intervals. A corner or BE seed breaks contiguous history.
        const bool third = gear && detail::gear3_ready(smooth, use_be_step, hit_breakpoint, h, t_prev - t_prev2);
        const auto weights = third ? detail::Gear3::weights(h, t_prev-t_prev2, t_prev2-t_prev3, t_prev3-t_prev4)
                                   : detail::Gear3{};
        if (third) {
            if (!weights.valid())
                return Diagnostic::error(StatusCode::NumericalFailure, "invalid Gear3 history spacing");
            alpha = weights.alpha;
            for (std::uint32_t i = 0; i < dim; ++i)
                history[i] = weights.previous(q_prev[i], q_prev2[i], q_prev3[i]) - alpha*q_prev[i];
        } else if (use_be_step) {
            alpha = 1.0 / h;
            for (std::uint32_t i = 0; i < dim; ++i) {
                history[i] = -alpha * q_prev[i];
            }
        } else if (use_bdf2_step) {
            const double h_prev = t_prev - t_prev2;
            const double r = h / h_prev;
            const double a0 = (1.0 + 2.0 * r) / (h * (1.0 + r));
            const double a1 = -(1.0 + r) / h;
            const double a2 = (r * r) / (h * (1.0 + r));
            alpha = a0;
            for (std::uint32_t i = 0; i < dim; ++i) {
                history[i] = a1 * q_prev[i] + a2 * q_prev2[i];
            }
        } else {
            /* Trapezoidal: F_n + (2/h) Q_n + (F_{n-1} - (2/h) Q_{n-1}) = 0. */
            alpha = 2.0 / h;
            for (std::uint32_t i = 0; i < dim; ++i) {
                history[i] = (soi_trap ? -displacement[i] : f_prev[i]) - alpha * q_prev[i];
            }
        }

        /* Compute Lagrange polynomial predictor for Milne LTE estimation. */
        double lte_scale = 0.0;
        int order = use_be_step ? 1 : 2;
        bool can_estimate_lte = false;
        if (third) {
            for (std::uint32_t i = 0; i < dim; ++i)
                x_pred[i] = weights.predict(x_prev[i], x_prev2[i], x_prev3[i], x_prev4[i]);
            order = 3;
            lte_scale = weights.error_scale;
            can_estimate_lte = true;
        } else if (steps_since_restart == 0u) {
            x_pred = x_prev;
        } else if (steps_since_restart == 1u || use_be_step) {
            const double h_prev = t_prev - t_prev2;
            const double slope_scale = h / h_prev;
            for (std::uint32_t i = 0; i < dim; ++i) {
                x_pred[i] = x_prev[i] + slope_scale * (x_prev[i] - x_prev2[i]);
            }
            if (use_be_step) {
                lte_scale = h / (h + h_prev);
                can_estimate_lte = true;
            }
        } else {
            const double d12 = t_prev - t_prev2;
            const double d13 = t_prev - t_prev3;
            const double d23 = t_prev2 - t_prev3;
            const double dt1 = t_curr - t_prev;
            const double dt2 = t_curr - t_prev2;
            const double dt3 = t_curr - t_prev3;
            const double l1 = (dt2 * dt3) / (d12 * d13);
            const double l2 = -(dt1 * dt3) / (d12 * d23);
            const double l3 = (dt1 * dt2) / (d13 * d23);
            for (std::uint32_t i = 0; i < dim; ++i) {
                x_pred[i] = l1 * x_prev[i] + l2 * x_prev2[i] + l3 * x_prev3[i];
            }
            if (use_bdf2_step) {
                const double r = h / d12;
                lte_scale = ((1.0 + r) * (1.0 + r) * h * h) / ((1.0 + 2.0 * r) * dt2 * dt3);
            } else {
                lte_scale = opts.soi_recovery && trap_history == 2
                    ? detail::trap_voltage_scale(h, dt2, d23)
                    : (h * h) / (2.0 * dt2 * dt3);
            }
            can_estimate_lte = true;
        }

        bool step_solve_ok = true;
        Diagnostic solve_diag = Diagnostic::success();

        if (plan.has_nonlinear) {
            // ARCH-QUAL-077. Use accepted history only. Never extrapolate
            // through a corner, a BE restart or an excessive voltage jump.
            bool warm = opts.soi_warm_start && steps_since_restart >= 2 && !use_be_step &&
                        !hit_breakpoint && h <= 2.0 * (t_prev - t_prev2);
            if (warm) {
                for (std::uint32_t i = 0; i < dim; ++i) {
                    if (!std::isfinite(x_pred[i]) || (i < plan.node_unknown_count &&
                        std::abs(x_pred[i] - x_prev[i]) > 0.25)) {
                        warm = false;
                        break;
                    }
                }
            }
            if (warm) ++res.warm_starts;
            x_curr = warm ? x_pred : x_prev;
            // Do not disturb electrically quiet inputs for the first load.
            // This affects only the seed, never the LTE predictor or solution.
            if (warm) {
                for (std::uint32_t i = 0; i < plan.node_unknown_count; ++i)
                    if (std::abs(x_curr[i] - x_prev[i]) <= opts.lte_abstol) x_curr[i] = x_prev[i];
            }
            solver::NewtonProblem prob{};
            prob.time_s = t_curr;
            prob.temperature_k = opts.common.temperature_k;
            prob.mode = AnalysisMode::Transient;
            prob.alpha = alpha;
            prob.history = history;
            if (native_stamps || opts.reuse_soi_stamps) prob.converged_stamps = &stamps;
            if (opts.bypass_soi_devices || opts.predict_soi_devices) prob.device_bypasses = &res.device_bypasses;
            if (opts.predict_soi_devices || opts.soi_local_bypass) prob.predicted_devices = &res.predicted_devices;

            solver::NewtonReport nrep{};
            prob.autonomous_soi = opts.autonomous_soi;
            if (opts.soi_certify) prob.certified_iterates = &res.certified_iterates;
            if (opts.profile) prob.osdi_calls = &res.osdi_calls;
            prob.workspace = &workspace;
            prob.profile = sample;
            {
                solver::SampleTimer timer(sample, &solver::TransientProfile::newton_ns);
                solve_diag = solver::solve_newton(plan, *solver, prob, opts.common.step_newton(), x_curr, nrep);
                res.total_newton_iterations += nrep.iterations;
                if (warm && !solve_diag.ok()) {
                    // Retry from the last accepted state before cutting h.
                    plan.rollback_all_trials();
                    ++res.warm_fallbacks;
                    x_curr = x_prev;
                    solve_diag = solver::solve_newton(plan, *solver, prob, opts.common.step_newton(), x_curr, nrep);
                    res.total_newton_iterations += nrep.iterations;
                }
            }
            if (!solve_diag.ok()) {
                plan.rollback_all_trials();
                step_solve_ok = false;
            } else {
                res.worst_backward_error = std::max(res.worst_backward_error, nrep.worst_backward_error);
            }
        } else {
            EvalContext ctx_zero{t_curr, opts.common.temperature_k, AnalysisMode::Transient, x_zero};
            StampTarget target_zero{f0, q0, g_vals, c_vals};
            if (auto d = plan.evaluate_all(ctx_zero, target_zero); !d.ok()) return d;

            if (!has_factor || std::abs(alpha - factored_alpha) > 1.0e-11 * std::max(1.0, std::abs(factored_alpha))) {
                for (std::size_t k = 0; k < a_vals.size(); ++k) {
                    a_vals[k] = g_vals[k] + alpha * c_vals[k];
                }
                if (auto d = solver->factor(a_vals); !d.ok()) return d;
                has_factor = true;
                factored_alpha = alpha;
            }

            for (std::uint32_t i = 0; i < dim; ++i) {
                rhs[i] = -f0[i] - history[i];
            }

            if (auto d = solver->solve(rhs, x_curr); !d.ok()) return d;
            const double berr = linalg::real_backward_error(plan.pattern, a_vals, x_curr, rhs);
            if (berr > opts.common.max_backward_error) {
                plan.rollback_all_trials();
                return Diagnostic::error(
                    StatusCode::NumericalFailure, "transient linear backward error exceeded tolerance");
            }
            res.worst_backward_error = std::max(res.worst_backward_error, berr);
        }

        if (!step_solve_ok) {
            /* Always allow Newton-failure step-halving down to min_step (standard SPICE transient recovery),
             * with single-step Backward Euler damping on steep switching edges. */
            if (h > min_step * 1.001) {
                ++res.rejected_steps;
                h_desired = std::max(min_step, 0.25 * h);
                force_be_retry = true;
                continue;
            }
            return solve_diag;
        }
        // A fast transition can span an entire channel region in a single
        // nominal interval. Subdivide before committing nonlinear history.
        // This is a resolution guard, not an LTE acceptance test.
        if (resolve_charge && h > min_step * 1.001) {
            double swing = 0.0;
            for (std::size_t i = 0; i < plan.node_unknown_count; ++i)
                swing = std::max(swing, std::abs(x_curr[i] - x_prev[i]));
            if (swing > 0.1) {
                plan.rollback_all_trials();
                ++res.rejected_steps;
                h_desired = std::max(min_step, h * std::clamp(0.08 / swing, 0.25, 0.5));
                continue;
            }
        }
        // Backward Euler uses the second divided difference of charge.
        // Retain the third-difference charge guard on both trap and
        // Gear3, using the actual method for terminal current scaling.
        // This is a separate ceiling from the voltage LTE. Compare in amperes,
        // retaining accepted history unchanged across a rejected trial.
        double proposal = 2.0 * h;
        double charge_proposal = proposal;
        double voltage_ratio = 0.0;
        bool measured_defect = false;
        EvalContext ctx_curr{t_curr, opts.common.temperature_k, AnalysisMode::Transient, x_curr};
        StampTarget target_curr{f_curr, q_curr, g_vals, c_vals};
        const bool have_final_stamps = stamps.valid;
        if (have_final_stamps) {
            // Consume once, before either LTE test. Commit/rollback is unchanged.
            f_curr.swap(stamps.f);
            q_curr.swap(stamps.q);
            g_vals.swap(stamps.g);
            c_vals.swap(stamps.c);
            stamps.valid = false;
            ++res.stamp_reuses;
        } else if (soi_trap) {
            if (auto d = plan.evaluate_all(ctx_curr, target_curr); !d.ok()) {
                plan.rollback_all_trials();
                return d;
            }
        }
        if (restart_grid && res.accepted_steps > 0) {
            const double k = t_prev - t_prev2;
            const double l = t_prev2 - t_prev3;
            // Trapezoidal charge limits are squared seconds. The square
            // root is monotone, so take it once after the terminal reduction.
            // Keep the existing growth cap separate to avoid squaring h.
            double charge_limit = std::numeric_limits<double>::infinity();
            // A trial order-two limit controls promotion and the next step,
            // never rejection of the current backward-Euler solution.
            const bool test_order = opts.soi_step_control && use_be_step && !hit_breakpoint && l > 0.0;
            double trial_square = std::numeric_limits<double>::infinity();
            auto limit_step = [&](double q, double p, double r, double oldest, const double* prior) {
                const double i = (q - p) / h, j = (p - r) / k;
                const double d2 = (i - j) / (h + k);
                const double error = use_be_step ? std::abs(d2) / 2.0 :
                    std::abs(d2 - (j - (r - oldest) / l) / (k + l)) / (12.0 * (h + k + l));
                // Divided differences use secants, but the tolerance
                // scales with the actual endpoint displacement currents.
                const double previous = prior ? *prior : j;
                const double current = third ? weights.current(q, p, r, oldest) :
                    prior && !use_be_step ? 2.0 * i - previous : i;
                const double tolerance = std::max(1e-12 + 1e-3 * std::max(std::abs(current), std::abs(previous)),
                    1e-3 * std::max({1e-14, std::abs(q), std::abs(p)}) / h);
                const double limit = 7.0 * tolerance / std::max(error, 1e-12);
                charge_limit = std::min(charge_limit, limit);
                if (test_order) {
                    const double third_diff = (d2 - (j - (r - oldest) / l) / (k + l)) / (h + (k + l));
                    const double trap_current = prior ? 2.0 * i - previous : i;
                    const double tol = std::max(1e-12 + 1e-3 * std::max(std::abs(trap_current), std::abs(previous)),
                        1e-3 * std::max({1e-14, std::abs(q), std::abs(p)}) / h);
                    trial_square = std::min(trial_square, 7.0 * tol / std::max(1e-12, std::abs(third_diff) / 12.0));
                }
            };
            if (charge_control || soi_trap) {
                for (const auto* cap : caps) {
                    auto charge = [&](const auto& x) {
                        auto v = [&](core::NodeId n) { return n.is_ground() ? 0.0 : x[n.value - 1]; };
                        return cap->farads * (v(cap->p) - v(cap->n));
                    };
                    limit_step(charge(x_curr), charge(x_prev), charge(x_prev2), charge(x_prev3), nullptr);
                }
            }
            for (const auto& state : histories) {
                const auto trial = state.device->trial_charges(opts.soi_step_control);
                for (std::size_t i = 0; i < trial.size(); ++i)
                    limit_step(trial[i], state.last[i], state.older[i], state.oldest[i], &state.current[i]);
            }
            proposal = std::min(proposal, use_be_step ? charge_limit : std::sqrt(charge_limit));
            charge_proposal = test_order ? std::min(2.0 * h, std::sqrt(trial_square)) : proposal;
            const bool charge_reject = proposal <= 0.9 * h;
            // ARCH-QUAL-042. Milne estimates the local voltage defect
            // from the variable-step predictor. Combine with the charge
            // limit before acceptance. The predictor restarts at corners.
            // A purely algebraic diagnostic has no integration defect.
            // Inspect the converged dQ/dx rather than matching model flags.
            if (soi_trap && !opts.soi_charge_lte && can_estimate_lte &&
                std::any_of(c_vals.begin(), c_vals.end(), [](double c) { return c != 0.0; })) {
                double norm = 0.0, predicted = 0.0, second = 0.0;
                std::size_t winner = 0;
                measured_defect = !third && track_defect && !use_be_step && trap_history == 2;
                const double ratio = measured_defect && have_defect ? h / (t_prev - t_prev2) : 0.0;
                for (std::size_t i = 0; i < voltage_peak.size(); ++i) {
                    const double scale = opts.lte_abstol + opts.lte_reltol *
                        std::max(voltage_peak[i], std::abs(x_curr[i]));
                    const double defect = lte_scale * (x_curr[i] - x_pred[i]);
                    if (measured_defect) trial_lte[i] = defect;
                    if (forecast && measured_defect && have_defect && (body.empty() || body[i]))
                        predicted = std::max(predicted,
                            detail::forecast_magnitude(defect, previous_lte[i], ratio) / scale);
                    const double magnitude = track_reversals && measured_defect && have_defect
                        ? detail::reversal_magnitude(defect, previous_lte[i], ratio)
                        : std::abs(defect);
                    const double score = magnitude / scale;
                    if (score > norm) {
                        second = norm;
                        norm = score;
                        winner = i;
                    } else if (score > second) second = score;
                }
                if (norm > 0.0) {
                    // Damp overshoot only on the next proposal. The cap is
                    // above h, so it cannot turn a rejection into acceptance.
                    if (opts.limit_soi_growth) proposal = std::min(proposal, 1.5 * h);
                    const double factor = std::pow(norm, -1.0 / (order + 1));
                    // Reserve phase margin for stationary tangents. Never
                    // relax the charge ceiling or change the exact default.
                    const double safety = inferred_body_charge ? 0.78 : 0.85;
                    const double measured = safety * h * factor;
                    // Count only strict reductions of the existing ceiling.
                    // A close runner-up limits the gain from relaxing one row.
                    if (opts.profile && measured < proposal && !charge_reject) {
                        auto& row = res.voltage_limits[winner];
                        if (measured <= 0.9 * h) ++row.retry;
                        else ++row.kept;
                        if (second >= 0.9 * norm) ++row.close_second;
                    }
                    proposal = std::min(proposal, measured);
                    if (forecast)
                        proposal = detail::forecast_growth(h, proposal, safety, norm, predicted);
                    if ((opts.soi_pi || opts.soi_filter) && !use_be_step)
                        voltage_ratio = std::min(2.0, safety * factor);
                }
            }
            // ARCH-QUAL-054. The algebraic P current has no charge state.
            // Estimate its linear interpolation defect from adjacent secants
            // within one ramp. Never mix slopes across a source breakpoint.
            if (!contact_currents.empty() && steps_since_restart > 0) {
                for (const auto& contact : contact_currents) {
                    const auto i = contact.branch;
                    // Project both endpoint Jacobians along the voltage chord.
                    // A large change in slope can hide a knee even when currents
                    // agree. Intersect the tangents to estimate its distance
                    // from the linear chord, in amperes, without evaluating
                    // the model at an unaccepted intermediate state.
                    double left = 0.0, right = 0.0;
                    for (const auto& term : contact.terms) {
                        const double delta = contact.sign * (x_curr[term.col] - x_prev[term.col]);
                        left += term.accepted * delta;
                        right += g_vals[term.slot] * delta;
                    }
                    // Use the intersection for a reversal or more than a
                    // twofold slope change. Leave smooth curvature to the
                    // ordinary chord estimator below.
                    if (std::abs(left - right) > 0.5 * std::max(std::abs(left), std::abs(right))) {
                        const double change = x_curr[i] - x_prev[i];
                        const double fraction = (change - right) / (left - right);
                        if (fraction > 0 && fraction < 1) {
                            const double peak = std::abs((left - change) * fraction);
                            if (peak > opts.lte_current_abstol)
                                proposal = std::min(proposal, h * std::clamp(fraction, 0.1, 0.8));
                        }
                    }
                    const double bend = (x_curr[i] - x_prev[i]) - (h / k) * (x_prev[i] - x_prev2[i]);
                    const double defect = std::abs(bend) * (0.25 * h / (h + k));
                    const double scale = opts.lte_current_abstol + opts.lte_reltol *
                        std::max(std::abs(x_curr[i]), std::abs(x_prev[i]));
                    if (defect > 0)
                        proposal = std::min(proposal, 0.85 * h * std::sqrt(scale / defect));
                }
            }
            if (proposal <= 0.9 * h) {
                plan.rollback_all_trials();
                if (h <= min_step) return Diagnostic::error(StatusCode::NumericalFailure,
                    "transient truncation error at minimum step");
                ++res.rejected_steps;
                if (soi_trap) {
                    if (charge_reject) ++res.charge_retries;
                    else if (!opts.soi_contact_lte) ++res.voltage_only_retries;
                }
                recovery_steps = opts.soi_retry_growth ? 2u : 0u;
                h_desired = std::max(min_step, proposal);
                continue;
            }
        }

        /* Adaptive LTE acceptance test (ARCH-EQ-004). */
        double err_norm = 0.0;
        // With two accepted points, the quadratic divided difference estimates
        // midpoint error for the straight segment exported between samples.
        // Never extrapolate a slope across a known source breakpoint.
        const bool have_slope = opts.adaptive && steps_since_restart > 0u;
        const bool control_error = opts.adaptive && (can_estimate_lte || (control_chords && have_slope));
        if (control_error) {
            const double previous_h = t_prev - t_prev2;
            for (std::uint32_t i = 0; i < dim; ++i) {
                const double predictor_error = can_estimate_lte
                    ? lte_scale * std::abs(x_curr[i] - x_pred[i]) : 0.0;
                const double bend = (x_curr[i] - x_prev[i]) -
                    (h / previous_h) * (x_prev[i] - x_prev2[i]);
                const double midpoint_error = std::abs(bend) * (0.25 * h / (h + previous_h));
                const double lte_i = control_chords ? std::max(predictor_error, midpoint_error) : predictor_error;
                const double scale_i =
                    (i < plan.node_unknown_count ? opts.lte_abstol : opts.lte_current_abstol) +
                    opts.lte_reltol * std::max(std::abs(x_curr[i]), std::abs(x_prev[i]));
                err_norm = std::max(err_norm, lte_i / scale_i);
            }
            if (err_norm > 1.0) {
                plan.rollback_all_trials();
                ++res.rejected_steps;
                // The minimum step limits retries, never the accuracy contract.
                if (h <= min_step) {
                    return Diagnostic::error(StatusCode::NumericalFailure,
                        "transient LTE exceeds tolerance at minimum step");
                }
                const double factor = std::clamp(
                    0.85 * std::pow(err_norm, -1.0 / static_cast<double>(order + 1)), 0.1, 0.5);
                h_desired = std::max(min_step, h * factor);
                continue;
            }
        }

        if (!soi_trap && !have_final_stamps) {
            if (auto d = plan.evaluate_all(ctx_curr, target_curr); !d.ok()) {
                plan.rollback_all_trials();
                return d;
            }
        }

        if (opts.common.enable_audits && can_audit_tran) {
            const auto audit_method =
                use_be_step
                    ? audit::TransientAuditMethod::BackwardEuler
                    : audit::TransientAuditMethod::Trapezoidal;
            auto step_audit = audit::audit_transient_step(
                plan, x_prev, x_curr, t_prev, t_curr, audit_method, opts.common.audit_options);
            if (step_audit.any_failed()) {
                plan.rollback_all_trials();
                return Diagnostic::error(
                    StatusCode::NumericalFailure, "independent transient physical audit failed");
            }
            merged_audit.merge_worst(step_audit);
        }

        for (auto& state : histories) {
            const auto trial = state.device->trial_charges(opts.soi_step_control);
            for (std::size_t i = 0; i < trial.size(); ++i) {
                const double slope = (trial[i] - state.last[i]) / h;
                state.current[i] = third ? weights.current(trial[i], state.last[i], state.older[i], state.oldest[i]) :
                    use_be_step ? slope : 2.0 * slope - state.current[i];
            }
            state.oldest.swap(state.older);
            state.older.swap(state.last);
            std::copy(trial.begin(), trial.end(), state.last.begin());
        }
        for (std::size_t i = 0; i < voltage_peak.size(); ++i)
            voltage_peak[i] = std::max(voltage_peak[i], std::abs(x_curr[i]));
        for (auto& contact : contact_currents)
            for (auto& term : contact.terms) term.accepted = g_vals[term.slot];
        if (opts.soi_step_control) {
            trap_ready = detail::promote_trap(hit_breakpoint, use_be_step, charge_proposal, h);
            proposal = std::min(proposal, charge_proposal);
        }
        force_be_retry = false; // Only an accepted step can complete recovery.
        plan.commit_all_trials();
        if (sink) {
            solver::SampleTimer timer(sample, &solver::TransientProfile::record_ns);
            if (auto d = sink->accept(t_curr, x_curr); !d.ok()) return d;
        } else res.samples.push_back(TransientSample{t_curr, x_curr});
        ++res.accepted_steps;
        res.min_step_used_s = (res.accepted_steps == 1u) ? h : std::min(res.min_step_used_s, h);
        res.max_step_used_s = std::max(res.max_step_used_s, h);

        if (track_defect)
            trap_history = third || use_be_step || hit_breakpoint ? 0u : std::min(2u, trap_history + 1);
        have_defect = measured_defect && !hit_breakpoint;
        if (have_defect) previous_lte.swap(trial_lte);

        /* Advance step-size proposal only on non-truncated steps so breakpoints don't collapse h. */
        if (restart_grid) {
            // Restart with BE at a corner, using the pre-cut proposal.
            // At a source corner the predictor has no usable slope.
            // BE local error scales as h^2. Reduce the conventional
            // one-tenth restart for stricter relative accuracy requests.
            const double restart = soi_trap
                ? 0.1 * std::sqrt(std::min(1.0, opts.lte_reltol / TransientOptions{}.lte_reltol))
                : 0.1;
            const double next = hit_breakpoint ? restart * h_desired :
                (res.accepted_steps == 1 ? h : proposal);
            double selected = hit_breakpoint && resolve_contact ? std::min(next, startup_step) : next;
            if (opts.soi_pi) {
                // Filter only an accepted proposal. Use the normalized
                // voltage step ratios so the third-order root is applied
                // once. Charge and voltage ceilings remain authoritative.
                if (!hit_breakpoint && voltage_ratio > 0 && prior_voltage_ratio > 0) {
                    const double pi = std::pow(voltage_ratio, 0.7) / std::pow(prior_voltage_ratio, 0.4);
                    selected = std::min(next, h * pi);
                }
                prior_voltage_ratio = hit_breakpoint ? 0.0 : voltage_ratio;
            }
            // Only accepted intervals reach this point. A corner or BE
            // restart discards the preceding voltage-error estimate.
            if (opts.soi_filter) {
                const double limit = hit_breakpoint || use_be_step ? 0.0 : h * voltage_ratio;
                const double filtered = detail::filtered_growth(h, selected, prior_voltage_limit, limit);
                if (filtered < selected) ++res.filtered_steps;
                selected = filtered;
                prior_voltage_limit = limit;
            }
            // ARCH-QUAL-079. Bound extrapolation without damping small increases.
            if (opts.soi_recovery && !hit_breakpoint && !use_be_step && selected > 1.5 * h) {
                selected = 1.5 * h;
                ++res.recovery_caps;
            }
            // Avoid immediately doubling back into the rejected interval.
            // Never change acceptance, restart seeds or a tighter LTE bound.
            // Limit both proposals while replacing the two preceding
            // intervals in the quadratic predictor. A corner resets it.
            if (hit_breakpoint) recovery_steps = 0;
            if (recovery_steps) {
                selected = std::min(selected, 1.5 * h);
                --recovery_steps;
            }
            // A growing step returns to trap and retains its normal growth bound.
            h_desired = std::clamp(selected, min_step, max_step);
        } else if (control_chords && !have_slope) {
            // Limit the first extrapolation before a measured error is available.
            h_desired = std::clamp(2.0 * h, min_step, max_step);
        } else if (control_error && !truncated_to_target) {
            if (err_norm < 1.0e-12) {
                h_desired = std::min(max_step, 2.0 * h);
            } else {
                const double factor = std::clamp(
                    0.9 * std::pow(err_norm, -1.0 / static_cast<double>(order + 1)), 0.5, 2.0);
                h_desired = std::clamp(h * factor, min_step, max_step);
            }
        } else if (!opts.adaptive && !truncated_to_target && h_desired < max_step) {
            /* Smoothly ramp back to fixed opts.step_s after any Newton-failure sub-step cut. */
            h_desired = std::min(max_step, 2.0 * h);
        }

        if (soi_trap) {
            // Do this only after acceptance. BE resets the old slope at
            // startup, retry or breakpoint. Gear3 supplies its endpoint
            // derivative for the following trapezoidal interval.
            for (std::size_t i = 0; i < dim; ++i)
                displacement[i] = third ? weights.current(q_curr[i], q_prev[i], q_prev2[i], q_prev3[i]) :
                    alpha * (q_curr[i] - q_prev[i]) -
                    (use_be_step ? 0.0 : displacement[i]);
        }
        /* Rotate multi-step history buffers. */
        if (gear) {
            if (third) ++res.gear3_steps;
            smooth = hit_breakpoint || use_be_step ? 0u : std::min(3u, smooth + 1u);
            x_prev4.swap(x_prev3);
            q_prev3.swap(q_prev2);
            t_prev4 = t_prev3;
        }
        x_prev3.swap(x_prev2);
        t_prev3 = t_prev2;
        x_prev2.swap(x_prev);
        q_prev2.swap(q_prev);
        t_prev2 = t_prev;
        x_prev.swap(x_curr);
        f_prev.swap(f_curr);
        q_prev.swap(q_curr);
        t_prev = t_curr;

        if (hit_breakpoint) {
            steps_since_restart = 0u;
        } else {
            ++steps_since_restart;
        }
    }

    res.solver_stats = solver->stats();
    if (opts.common.enable_audits) {
        if (can_audit_tran) {
            res.audit = std::move(merged_audit);
        } else if (opts.method == IntegrationMethod::Bdf2) {
            res.audit = make_unavailable_audit(
                "BDF2 multi-step transient excluded from 1-step BE/Trapezoidal discrete energy audit");
        } else {
            res.audit = make_unavailable_audit(
                "nonlinear/coupled transient excluded from standalone linear energy audit");
        }
    }
    out_result = std::move(res);
    return Diagnostic::success();
}

}  // namespace spice::analysis
