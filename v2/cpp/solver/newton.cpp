#include "solver/newton.hpp"

#include "core/contracts.hpp"
#include "core/simd.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <vector>

namespace spice::solver {

namespace {

using core::Diagnostic;
using core::StatusCode;
using dae::EvalContext;
using dae::StampTarget;

struct SourceScaleGuard {
    devices::CompiledPlan& plan;
    ~SourceScaleGuard() { plan.set_source_scale(1.0); }
};

/* Compute dimensional scaled infinity norm of residual R(x) (ARCH-EQ-002) via C++26 std::simd. */
double scaled_residual_norm(
    const devices::CompiledPlan& plan,
    std::span<const double> res,
    std::span<const double> x,
    const NewtonOptions& opts) noexcept {
    SPICE_CONTRACT_PRE(res.size() == x.size());
    SPICE_CONTRACT_PRE(plan.node_unknown_count <= res.size());
    return simd::scaled_residual_inf_norm(
        res, x, plan.node_unknown_count, opts.iabstol, opts.vabstol, opts.reltol);
}

/* Compute dimensional scaled infinity norm of Newton update dx (ARCH-EQ-002) via C++26 std::simd. */
double scaled_update_norm(
    const devices::CompiledPlan& plan,
    std::span<const double> x,
    std::span<const double> dx,
    const NewtonOptions& opts) noexcept {
    SPICE_CONTRACT_PRE(x.size() == dx.size());
    SPICE_CONTRACT_PRE(plan.node_unknown_count <= dx.size());
    return simd::scaled_update_inf_norm(
        x, dx, plan.node_unknown_count, opts.vabstol, opts.iabstol, opts.reltol);
}

Diagnostic evaluate_residual_and_jacobian(
    const devices::CompiledPlan& plan,
    const NewtonProblem& problem,
    double gmin,
    std::span<const double> x,
    std::size_t newton_iter,
    bool enable_limiting,
    bool is_line_search_probe,
    NewtonScratch& s,
    bool permit_prediction = false) {
    SPICE_CONTRACT_PRE(x.size() == plan.unknown_count());
    SPICE_CONTRACT_PRE(s.res.size() == plan.unknown_count());
    SPICE_CONTRACT_PRE(s.jac.size() == plan.pattern.nnz());
    SPICE_CONTRACT_PRE(gmin >= 0.0);

    EvalContext ctx{problem.time_s, problem.temperature_k, problem.mode, x,
                    newton_iter, enable_limiting, is_line_search_probe, problem.device_bypasses,
                    permit_prediction ? problem.predicted_devices : nullptr, problem.autonomous_soi, problem.osdi_calls};
    s.step_limited = false;
    StampTarget target{s.f, s.q, s.g, s.c, s.f_lim, s.q_lim, &s.step_limited};
    {
        SampleTimer timer(problem.profile, &TransientProfile::device_ns);
        if (auto d = plan.evaluate_all(ctx, target); !d.ok()) return d;
    }

    const std::uint32_t dim = plan.unknown_count();
    const bool has_hist = (problem.history.size() == dim);
    const bool res_ok = has_hist
        ? simd::linear_combine2_add(s.res, problem.f_scale, s.f, problem.alpha, s.q, problem.history)
        : simd::linear_combine2(s.res, problem.f_scale, s.f, problem.alpha, s.q);
    if (!res_ok) {
        return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite Newton residual");
    }
    if (gmin > 0.0 && plan.node_unknown_count > 0) {
        simd::axpy(
            std::span<double>(s.res.data(), plan.node_unknown_count),
            gmin,
            x.first(plan.node_unknown_count));
        if (!std::isfinite(simd::max_abs(std::span<const double>(s.res.data(), plan.node_unknown_count)))) {
            return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite Newton residual");
        }
    }

    if (!simd::linear_combine2(s.jac, problem.f_scale, s.g, problem.alpha, s.c)) {
        return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite Newton Jacobian");
    }
    if (gmin > 0.0) {
        for (std::size_t i = 0; i < plan.node_diag_slots.size(); ++i) {
            if (plan.node_diag_slots[i].has_value()) {
                s.jac[plan.node_diag_slots[i]->value] += gmin;
            }
        }
    }
    return Diagnostic::success();
}

/* Single damped Newton stage at fixed (gmin, source_scale). */
Diagnostic run_newton_stage(
    const devices::CompiledPlan& plan,
    linalg::RealLinearSolver& linear_solver,
    const NewtonProblem& problem,
    const NewtonOptions& opts,
    double gmin,
    std::vector<double>& x,
    NewtonScratch& s,
    NewtonReport& report,
    bool monotone = true, bool direct = false) {
    const std::uint32_t dim = plan.unknown_count();
    SPICE_CONTRACT_PRE(x.size() == dim);
    SPICE_CONTRACT_PRE(opts.max_iterations > 0);

    bool state_valid = false;
    // Certification requires a real residual at this exact iterate.
    // An earlier rejected tangent does not taint a subsequent exact probe.
    bool exact_iterate = true;
    double cached_res_norm = std::numeric_limits<double>::infinity();

    for (std::size_t iter = 0; iter < opts.max_iterations; ++iter) {
        if (!state_valid) {
            if (auto d = evaluate_residual_and_jacobian(
                    plan, problem, gmin, x, iter, plan.has_osdi, false, s);
                !d.ok()) {
                return d;
            }
            cached_res_norm = scaled_residual_norm(plan, s.res, x, opts);
        }
        const bool was_limited = s.step_limited;
        const double res_norm = cached_res_norm;
        if (!std::isfinite(res_norm)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite scaled residual norm");
        }

        /* Include OSDI limiting RHS: J * dx = -(F(v_lim) + F_lim + alpha*(Q(v_lim) + Q_lim) + hist)
         * where F_lim = G(v_lim) * (x_solve - v_lim), Q_lim = C(v_lim) * (x_solve - v_lim). */
        simd::negated_limiting_rhs(s.rhs, s.res, problem.f_scale, s.f_lim, problem.alpha, s.q_lim);
        {
            SampleTimer timer(problem.profile, &TransientProfile::linear_ns);
            if (auto d = linear_solver.factor(s.jac); !d.ok()) return d;
            if (auto d = linear_solver.solve(s.rhs, s.dx); !d.ok()) return d;
        }
        ++report.linear_solves;

        double berr;
        {
            SampleTimer timer(problem.profile, &TransientProfile::error_ns);
            berr = linalg::real_backward_error(plan.pattern, s.jac, s.dx, s.rhs);
        }
        report.worst_backward_error = std::max(report.worst_backward_error, berr);
        if (!std::isfinite(berr) || berr > opts.max_backward_error) {
            return Diagnostic::error(
                StatusCode::NumericalFailure, "Newton linear backward error exceeded tolerance");
        }

        const double upd_norm = scaled_update_norm(plan, x, s.dx, opts);
        ++report.iterations;

        /* Cap maximum node-voltage step size to avoid exponential overflow, then backtrack if needed. */
        double step_scale = 1.0;
        if (opts.max_voltage_step > 0.0 && plan.node_unknown_count > 0) {
            const double max_dv = simd::max_abs(
                std::span<const double>(s.dx.data(), plan.node_unknown_count));
            if (max_dv > opts.max_voltage_step) {
                step_scale = opts.max_voltage_step / max_dv;
            }
        }

        // ARCH-QUAL-084. Certify the current physical iterate using its
        // actual residual and the unscaled correction just solved for.
        // Keep x and all four stamps together. Do not apply a correction
        // without evaluating it. Exclude seeds, predictions and recovery.
        if (direct && problem.certified_iterates && problem.autonomous_soi &&
            problem.mode == dae::AnalysisMode::Transient && problem.converged_stamps &&
            exact_iterate && !plan.has_stateful_osdi && state_valid &&
            !was_limited && step_scale == 1.0 && res_norm <= 1.0 && upd_norm <= 0.01) {
            ++*problem.certified_iterates;
            report.max_scaled_residual = res_norm;
            report.max_scaled_update = upd_norm;
            return Diagnostic::success();
        }

        bool used_full_step = (step_scale == 1.0);
        double post_res_norm = std::numeric_limits<double>::infinity();
        state_valid = false;

        if (was_limited) {
            /* When OSDI $limit is active, res(x) was evaluated at v_lim != x; apply the limited
             * Newton step directly and force another iteration before testing convergence. */
            simd::axpy(x, step_scale, s.dx);
            if (auto d = evaluate_residual_and_jacobian(
                    plan, problem, gmin, x, iter + 1u, false, true, s);
                !d.ok()) {
                return d;
            }
            post_res_norm = scaled_residual_norm(plan, s.res, x, opts);
        } else {
            /* Backtracking line search on scaled residual norm.
             * Try the full Newton step (lambda=1.0) first so high-voltage rails (e.g. 100V-600V
             * power IGBTs/VDMOS) jump directly in O(1) iterations; when accepted, reuse the
             * freshly computed residual & Jacobian directly on the next iteration (eliminating
             * 2 redundant full device/Jacobian evaluations per Newton iteration). */
            bool accepted = false;
            double best_cand_norm = std::numeric_limits<double>::infinity();
            std::vector<double> best_cand;

            // The accepted probe already evaluated iter+1 at exactly
            // the next bias. Only stateful OSDI instances can enable
            // limiting or advance limiter state on the next evaluation.
            const bool reusable = !plan.has_stateful_osdi;
            auto try_lambda = [&](double lam) -> bool {
                std::copy(x.begin(), x.end(), s.x_cand.begin());
                simd::axpy(s.x_cand, lam, s.dx);
                const auto before = problem.predicted_devices ? *problem.predicted_devices : 0u;
                if (auto d = evaluate_residual_and_jacobian(
                        // Only a nonconverged update may use a tangent. A
                        // candidate eligible for acceptance always evaluates
                        // the actual model before history can be published.
                        // ARCH-QUAL-087. Reserve later autonomous iterations for
                        // exact stamps so a quiet device cannot prevent early exit.
                        plan, problem, gmin, s.x_cand, iter + 1u, false, true, s,
                        upd_norm > 1.0 && (!problem.autonomous_soi || iter == 0));
                    d.ok()) {
                    const double cand_norm = scaled_residual_norm(plan, s.res, s.x_cand, opts);
                    if (std::isfinite(cand_norm)) {
                        if (!monotone || cand_norm <= res_norm * (1.0 - 1.0e-4 * lam) || cand_norm <= 1.0) {
                            x.swap(s.x_cand);
                            used_full_step = (lam == 1.0);
                            post_res_norm = cand_norm;
                            cached_res_norm = cand_norm;
                            exact_iterate = !problem.predicted_devices || before == *problem.predicted_devices;
                            state_valid = reusable;
                            return true;
                        }
                        // A fallback copy is needed only for rejected probes.
                        if (cand_norm < best_cand_norm) {
                            best_cand_norm = cand_norm;
                            best_cand = s.x_cand;
                        }
                    }
                }
                return false;
            };

            // Auxiliary output rows can lag their physical controls by one iteration.
            // A recovery pass may cross that residual increase, still requiring
            // an unscaled final update and the same physical residual checks.
            double lambda = monotone ? 1.0 : step_scale;
            for (int ls = 0; ls < 14; ++ls) {
                if (try_lambda(lambda)) {
                    accepted = true;
                    break;
                }
                lambda *= 0.5;
            }
            if (!accepted && step_scale < 1.0) {
                accepted = try_lambda(step_scale);
            }
            if (!accepted) {
                if (!best_cand.empty()) {
                    x = std::move(best_cand);
                    if (auto d = evaluate_residual_and_jacobian(
                            plan, problem, gmin, x, iter + 1u, false, true, s);
                        !d.ok()) {
                        return d;
                    }
                    post_res_norm = scaled_residual_norm(plan, s.res, x, opts);
                    cached_res_norm = post_res_norm;
                    exact_iterate = true;
                    state_valid = reusable;
                } else {
                    return Diagnostic::error(
                        StatusCode::NumericalFailure, "Newton line search failed to find finite candidate");
                }
            }
        }

        report.max_scaled_residual = post_res_norm;
        report.max_scaled_update = upd_norm;

        if (!was_limited && post_res_norm <= 1.0 && upd_norm <= 1.0 && used_full_step) {
            return Diagnostic::success();
        }
    }

    return Diagnostic::error(
        StatusCode::NumericalFailure, "Newton iteration budget exhausted without convergence");
}

}  // namespace

Diagnostic solve_newton(
    devices::CompiledPlan& plan,
    linalg::RealLinearSolver& linear_solver,
    const NewtonProblem& problem,
    const NewtonOptions& opts,
    std::vector<double>& in_out_x,
    NewtonReport& out_report) {
    const std::uint32_t dim = plan.unknown_count();
    if (in_out_x.size() != dim) in_out_x.assign(dim, 0.0);

    if (problem.converged_stamps) problem.converged_stamps->valid = false;
    out_report = NewtonReport{};
    NewtonScratch local;
    auto& scratch = problem.workspace ? *problem.workspace : local;
    scratch.resize(dim, plan.pattern.nnz());

    /* Stage 1: Direct physical Newton from caller guess (gmin = 0, source_scale = 1.0). */
    auto& x = scratch.trial;
    x = in_out_x;
    if (auto d = run_newton_stage(plan, linear_solver, problem, opts, 0.0, x, scratch, out_report, true, true);
        d.ok()) {
        // The physical residual and full correction tests succeeded for the returned iterate.
        // Recovery stages, limiters and other analysis modes always re-evaluate.
        if (auto* stamps = problem.converged_stamps;
            stamps && problem.mode == dae::AnalysisMode::Transient && !plan.has_stateful_osdi && !scratch.step_limited) {
            stamps->f.swap(scratch.f);
            stamps->q.swap(scratch.q);
            stamps->g.swap(scratch.g);
            stamps->c.swap(scratch.c);
            stamps->valid = true;
        }
        in_out_x.swap(x);
        out_report.converged = true;
        out_report.final_gmin_siemens = 0.0;
        return Diagnostic::success();
    }

    /* Stage 1b: For DC/OP solves (alpha == 0) that fail immediately at x = 0 (<= 2 iterations,
     * e.g. ln(v(1)) or R='1k*v(200)' hitting domain/zero-divisor errors before sources are stamped),
     * retry direct physical Newton seeded from grounded independent voltage sources. */
    const bool is_tran_mode = (problem.mode == dae::AnalysisMode::Transient);
    // At a transient edge the previous solution can be far from the new
    // prescribed voltages. Retry on the exact source manifold before
    // perturbing the network, retaining the accepted charge history.
    if (is_tran_mode || plan.has_osdi || (problem.alpha == 0.0 && out_report.iterations <= 2u)) {
        plan.rollback_all_trials();
        std::vector<double> x_seed = in_out_x;
        plan.seed_grounded_voltage_sources(x_seed, 1.0, is_tran_mode, problem.time_s);
        if (auto d = run_newton_stage(plan, linear_solver, problem, opts, 0.0, x_seed, scratch, out_report, !plan.has_osdi);
            d.ok()) {
            in_out_x = std::move(x_seed);
            out_report.converged = true;
            out_report.final_gmin_siemens = 0.0;
            return Diagnostic::success();
        }
    }

    /* Stage 2: Staged Gmin stepping ending with mandatory physical gmin = 0 solve (ARCH-EQ-002). */
    if (opts.enable_gmin_stepping) {
        out_report.used_gmin_continuation = true;
        std::vector<double> xg = in_out_x;
        const double gmin_schedule[] = {1.0e-3, 1.0e-6, 1.0e-9, 1.0e-12, 0.0};
        bool stage_ok = true;
        for (double gmin : gmin_schedule) {
            if (auto d = run_newton_stage(plan, linear_solver, problem, opts, gmin, xg, scratch, out_report);
                !d.ok()) {
                stage_ok = false;
                break;
            }
        }
        if (stage_ok) {
            in_out_x = std::move(xg);
            out_report.converged = true;
            out_report.final_gmin_siemens = 0.0;
            return Diagnostic::success();
        }
    }

    /* Stage 3: Adaptive source stepping from 0 -> 1.0, ending at exact source_scale = 1.0, gmin = 0.
     * Safe whenever alpha == 0.0 (both .OP and t=0 transient operating-point startup). */
    if (opts.enable_source_stepping && problem.alpha == 0.0) {
        out_report.used_source_continuation = true;
        SourceScaleGuard guard{plan};
        const double assist_gmins[] = {0.0, 1.0e-9, 1.0e-6};
        for (double gmin_assist : assist_gmins) {
            if (out_report.iterations > 1200u) break;
            std::vector<double> xs(dim, 0.0);
            plan.set_source_scale(0.0);
            if (!run_newton_stage(plan, linear_solver, problem, opts, gmin_assist, xs, scratch, out_report).ok()) {
                continue;
            }
            double sc = 0.0;
            double dsc = 0.1;
            bool ramp_ok = true;
            for (int step = 0; step < 48 && sc < 1.0 - 1.0e-12; ++step) {
                if (out_report.iterations > 1200u) {
                    ramp_ok = false;
                    break;
                }
                const double sc_next = std::min(1.0, sc + dsc);
                plan.set_source_scale(sc_next);
                std::vector<double> xc = xs;
                const std::size_t it_before = out_report.iterations;
                if (run_newton_stage(plan, linear_solver, problem, opts, gmin_assist, xc, scratch, out_report).ok()) {
                    xs = std::move(xc);
                    sc = sc_next;
                    if (out_report.iterations - it_before <= 8u) {
                        dsc = std::min(0.25, dsc * 1.5);
                    }
                } else {
                    dsc *= 0.5;
                    if (dsc < 1.0e-3) {
                        ramp_ok = false;
                        break;
                    }
                }
            }
            if (!ramp_ok || sc < 1.0 - 1.0e-12) continue;

            /* Mandatory physical final solve at exact source_scale = 1.0, gmin = 0.0 (ARCH-EQ-002). */
            plan.set_source_scale(1.0);
            bool polish_ok = true;
            if (gmin_assist > 0.0) {
                const double tail_gmins[] = {1.0e-9, 1.0e-12, 0.0};
                for (double tg : tail_gmins) {
                    if (tg >= gmin_assist) continue;
                    if (!run_newton_stage(plan, linear_solver, problem, opts, tg, xs, scratch, out_report).ok()) {
                        polish_ok = false;
                        break;
                    }
                }
            }
            if (polish_ok) {
                in_out_x = std::move(xs);
                out_report.converged = true;
                out_report.final_gmin_siemens = 0.0;
                return Diagnostic::success();
            }
        }
    }

    // Pseudo-time relaxation of the physical DC equations, with a
    // diagonal conductance to the last accepted node potentials.
    if (opts.enable_gmin_stepping && problem.alpha == 0.0 && problem.history.empty()) {
        std::vector<double> anchor(dim, 0.0), history(dim, 0.0);
        plan.seed_grounded_voltage_sources(anchor, 1.0, is_tran_mode, problem.time_s);
        // In siemens. Bound artificial stages separately from the caller's
        // per-stage Newton budget. Never feed a rejected iterate forward.
        bool have_anchor = false;
        double shunt = 0.01;
        NewtonProblem relaxed = problem;
        relaxed.history = history;
        for (int step = 0; step < 96 && shunt <= 1.0; ++step) {
            for (std::size_t i = 0; i < plan.node_unknown_count; ++i)
                history[i] = -shunt * anchor[i];
            auto trial = anchor;
            plan.rollback_all_trials();
            NewtonOptions bounded = opts;
            bounded.max_iterations = std::min<std::size_t>(24, opts.max_iterations);
            if (!run_newton_stage(plan, linear_solver, relaxed, bounded, shunt, trial, scratch, out_report, false).ok()) {
                shunt *= 2.0;
                continue;
            }
            double change = 0.0;
            for (std::size_t i = 0; i < plan.node_unknown_count; ++i)
                change = std::max(change, std::abs(trial[i] - anchor[i]));
            anchor = std::move(trial);
            have_anchor = true;
            if (change < 0.05 || shunt < 1e-8) {
                auto physical = anchor;
                // Only the original unanchored equations can authorize publication.
                plan.rollback_all_trials();
                if (run_newton_stage(plan, linear_solver, problem, opts, 0.0, physical,
                                     scratch, out_report, false).ok()) {
                    in_out_x = std::move(physical);
                    out_report.converged = true;
                    out_report.final_gmin_siemens = 0.0;
                    return Diagnostic::success();
                }
            }
            shunt *= change < 0.1 ? 0.4 : 0.85;
        }
        // A relaxed solution may balance only through the artificial shunt.
        // Diagnose that point once against physical KCL, with no limiting,
        // prediction or history. Never promote the probe to a solution.
        plan.rollback_all_trials();
        if (have_anchor && problem.f_scale == 1.0 && plan.node_unknown_count > 0 &&
            plan.signals.size() >= plan.node_unknown_count &&
            evaluate_residual_and_jacobian(plan, problem, 0.0, anchor, 0, false, true, scratch).ok()) {
            const auto nodes = std::span<const double>(scratch.res).first(plan.node_unknown_count);
            const auto worst = std::max_element(nodes.begin(), nodes.end(),
                [](double a, double b) { return std::abs(a) < std::abs(b); });
            const auto row = static_cast<std::size_t>(worst - nodes.begin());
            if (std::abs(*worst) > opts.iabstol) {
                const auto& id = plan.signals[row].id;
                plan.rollback_all_trials();
                out_report.converged = false;
                return Diagnostic::error(StatusCode::NumericalFailure,
                    std::format("Newton and continuation recovery failed to converge, last relaxed trial "
                                "without artificial shunt: largest KCL residual at {} = {:.6e} A (node {:.6e} V)",
                                id, *worst, anchor[row]), id);
            }
        }
        plan.rollback_all_trials();
    }

    out_report.converged = false;
    return Diagnostic::error(
        StatusCode::NumericalFailure, "Newton and continuation recovery failed to converge");
}

}  // namespace spice::solver
