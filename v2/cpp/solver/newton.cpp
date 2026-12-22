#include "solver/newton.hpp"

#include "core/contracts.hpp"
#include "core/simd.hpp"

#include <algorithm>
#include <cmath>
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

struct NewtonScratch {
    std::vector<double> f;
    std::vector<double> q;
    std::vector<double> f_lim;
    std::vector<double> q_lim;
    std::vector<double> g;
    std::vector<double> c;
    std::vector<double> jac;
    std::vector<double> res;
    std::vector<double> rhs;
    std::vector<double> dx;
    std::vector<double> x_cand;
    std::vector<double> best_cand;
    std::vector<double> x_work;
    bool step_limited{false};

    void resize(std::uint32_t dim, std::size_t nnz) {
        f.resize(dim);
        q.resize(dim);
        f_lim.resize(dim);
        q_lim.resize(dim);
        g.resize(nnz);
        c.resize(nnz);
        jac.resize(nnz);
        res.resize(dim);
        rhs.resize(dim);
        dx.resize(dim);
        x_cand.resize(dim);
        best_cand.resize(dim);
        x_work.resize(dim);
    }
};

/* Compute dimensional scaled infinity norm of residual R(x) (ARCH-EQ-002).
 * KCL rows scale against node current tolerances via C++26 std::simd; branch voltage rows
 * scale against the associated terminal node voltages rather than branch current magnitude. */
double scaled_residual_norm(
    const devices::CompiledPlan& plan,
    std::span<const double> res,
    std::span<const double> x,
    const NewtonOptions& opts) noexcept {
    SPICE_CONTRACT_PRE(res.size() == x.size());
    SPICE_CONTRACT_PRE(plan.node_unknown_count <= res.size());
    const std::size_t n_nodes = plan.node_unknown_count;
    if (plan.branch_terminals.size() != res.size() - n_nodes) {
        return simd::scaled_residual_inf_norm(
            res, x, n_nodes, opts.iabstol, opts.vabstol, opts.reltol);
    }
    double worst = simd::scaled_residual_inf_norm(
        res.first(n_nodes), x.first(n_nodes), n_nodes, opts.iabstol, opts.vabstol, opts.reltol);
    if (!std::isfinite(worst)) return worst;
    for (std::size_t k = 0u; k < plan.branch_terminals.size(); ++k) {
        const std::size_t row = n_nodes + k;
        const double r = res[row];
        if (!std::isfinite(r)) return std::numeric_limits<double>::infinity();
        const auto [up, un] = plan.branch_terminals[k];
        const double vp = (up.has_value() && up->value < x.size()) ? std::abs(x[up->value]) : 0.0;
        const double vn = (un.has_value() && un->value < x.size()) ? std::abs(x[un->value]) : 0.0;
        const double mag = std::max(std::max(1.0, std::abs(x[row])), std::max(vp, vn));
        const double scale = opts.vabstol + opts.reltol * mag;
        worst = std::max(worst, std::abs(r) / scale);
    }
    return worst;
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
    double ptc_gdiag = 0.0,
    std::span<const double> ptc_x_prev = {}) {
    SPICE_CONTRACT_PRE(x.size() == plan.unknown_count());
    SPICE_CONTRACT_PRE(s.res.size() == plan.unknown_count());
    SPICE_CONTRACT_PRE(s.jac.size() == plan.pattern.nnz());
    SPICE_CONTRACT_PRE(gmin >= 0.0 && ptc_gdiag >= 0.0);

    EvalContext ctx{problem.time_s, problem.temperature_k, problem.mode, x,
                    newton_iter, enable_limiting, is_line_search_probe,
                    problem.alpha == 0.0};
    s.step_limited = false;
    StampTarget target{s.f, s.q, s.g, s.c, s.f_lim, s.q_lim, &s.step_limited};
    if (auto d = plan.evaluate_all(ctx, target); !d.ok()) return d;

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
    if (ptc_gdiag > 0.0 && ptc_x_prev.size() == dim && plan.node_unknown_count > 0) {
        for (std::size_t i = 0; i < plan.node_unknown_count; ++i) {
            s.res[i] += ptc_gdiag * (x[i] - ptc_x_prev[i]);
        }
    }

    if (!simd::linear_combine2(s.jac, problem.f_scale, s.g, problem.alpha, s.c)) {
        return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite Newton Jacobian");
    }
    const double total_gdiag = gmin + ptc_gdiag;
    if (total_gdiag > 0.0) {
        for (std::size_t i = 0; i < plan.node_diag_slots.size(); ++i) {
            if (plan.node_diag_slots[i].has_value()) {
                s.jac[plan.node_diag_slots[i]->value] += total_gdiag;
            }
        }
    }
    return Diagnostic::success();
}

/* Single damped Newton stage at fixed (gmin, source_scale, optional PTC term). */
Diagnostic run_newton_stage(
    const devices::CompiledPlan& plan,
    linalg::RealLinearSolver& linear_solver,
    const NewtonProblem& problem,
    const NewtonOptions& opts,
    double gmin,
    std::vector<double>& x,
    NewtonScratch& s,
    NewtonReport& report,
    std::size_t max_iters_override = 0u,
    double ptc_gdiag = 0.0,
    std::span<const double> ptc_x_prev = {},
    std::size_t* out_stage_iters = nullptr,
    bool early_bail_on_stagnation = false) {
    const std::uint32_t dim = plan.unknown_count();
    SPICE_CONTRACT_PRE(x.size() == dim);
    const std::size_t max_iters = (max_iters_override > 0u) ? max_iters_override : opts.max_iterations;
    SPICE_CONTRACT_PRE(max_iters > 0);

    bool state_valid = false;
    double cached_res_norm = std::numeric_limits<double>::infinity();
    std::size_t stagnant_iters = 0u;

    for (std::size_t iter = 0; iter < max_iters; ++iter) {
        if (!state_valid) {
            if (auto d = evaluate_residual_and_jacobian(
                    plan, problem, gmin, x, iter, plan.has_osdi, false, s, ptc_gdiag, ptc_x_prev);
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
        if (auto d = linear_solver.factor(s.jac); !d.ok()) return d;
        if (auto d = linear_solver.solve(s.rhs, s.dx); !d.ok()) return d;
        ++report.linear_solves;

        double berr = linalg::real_backward_error(plan.pattern, s.jac, s.dx, s.rhs);
        if (!std::isfinite(berr) || berr > opts.max_backward_error) {
            linear_solver.invalidate_numeric();
            if (auto d = linear_solver.factor(s.jac); !d.ok()) return d;
            if (auto d = linear_solver.solve(s.rhs, s.dx); !d.ok()) return d;
            ++report.linear_solves;
            berr = linalg::real_backward_error(plan.pattern, s.jac, s.dx, s.rhs);
        }
        report.worst_backward_error = std::max(report.worst_backward_error, berr);
        if (!std::isfinite(berr) || berr > opts.max_backward_error) {
            return Diagnostic::error(
                StatusCode::NumericalFailure, "Newton linear backward error exceeded tolerance");
        }

        const double upd_norm = scaled_update_norm(plan, x, s.dx, opts);
        ++report.iterations;
        if (out_stage_iters != nullptr) ++(*out_stage_iters);

        if (!was_limited && problem.alpha > 0.0 && iter >= 1u && res_norm <= 1.0 && upd_norm <= 1.0) {
            report.max_scaled_residual = res_norm;
            report.max_scaled_update = upd_norm;
            return Diagnostic::success();
        }

        /* Cap maximum node-voltage step size to avoid exponential overflow, then backtrack if needed. */
        const double max_dv = (plan.node_unknown_count > 0)
                                  ? simd::max_abs(std::span<const double>(s.dx.data(), plan.node_unknown_count))
                                  : 0.0;
        double step_scale = 1.0;
        if (opts.max_voltage_step > 0.0 && max_dv > opts.max_voltage_step) {
            step_scale = opts.max_voltage_step / max_dv;
        }

        bool used_full_step = (step_scale == 1.0);
        bool armijo_accepted = false;
        double post_res_norm = std::numeric_limits<double>::infinity();
        state_valid = false;

        if (was_limited) {
            /* When OSDI $limit is active, res(x) was evaluated at v_lim != x; apply the limited
             * Newton step directly and force another iteration before testing convergence. */
            simd::axpy(x, step_scale, s.dx);
            if (auto d = evaluate_residual_and_jacobian(
                    plan, problem, gmin, x, iter + 1u, false, true, s, ptc_gdiag, ptc_x_prev);
                !d.ok()) {
                return d;
            }
            post_res_norm = scaled_residual_norm(plan, s.res, x, opts);
        } else {
            /* Backtracking line search using fixed-weight scaled_residual_norm evaluated at the
             * current iterate x so KCL and branch rows stay commensurately scaled while
             * preserving strict descent phi'(0+) = -phi(0) < 0 along dx.
             * Try lambda = 1.0 first; when step_scale < 0.5, jump into the voltage trust region
             * immediately before halving to avoid burning 14 full evaluations outside trust region. */
            bool accepted = false;
            bool has_best_cand = false;
            double best_cand_merit = std::numeric_limits<double>::infinity();

            auto try_lambda = [&](double lam) -> bool {
                std::copy(x.begin(), x.end(), s.x_cand.begin());
                simd::axpy(s.x_cand, lam, s.dx);
                if (auto d = evaluate_residual_and_jacobian(
                        plan, problem, gmin, s.x_cand, iter + 1u, false, true, s, ptc_gdiag, ptc_x_prev);
                    d.ok()) {
                    const double cand_norm = scaled_residual_norm(plan, s.res, s.x_cand, opts);
                    const double cand_merit = scaled_residual_norm(plan, s.res, x, opts);
                    if (std::isfinite(cand_norm) && std::isfinite(cand_merit)) {
                        if (cand_merit < best_cand_merit) {
                            best_cand_merit = cand_merit;
                            std::copy(s.x_cand.begin(), s.x_cand.end(), s.best_cand.begin());
                            has_best_cand = true;
                        }
                        const bool armijo_ok = (cand_merit <= res_norm * (1.0 - 1.0e-4 * lam));
                        const bool exact_ok = (res_norm == 0.0 && cand_merit == 0.0);
                        const bool noise_floor_ok = (lam == 1.0 && cand_merit <= 1.0e-6 && cand_norm <= 1.0e-6);
                        const bool converged_ok = (cand_norm <= 1.0 && upd_norm <= 1.0);
                        const bool tran_switch_ok = (problem.alpha > 0.0 && iter < 4u && lam == 1.0 &&
                                                     max_dv <= 2.5 && cand_norm < 1.0e14);
                        if (armijo_ok || exact_ok || noise_floor_ok || converged_ok || tran_switch_ok) {
                            x.swap(s.x_cand);
                            used_full_step = (lam == 1.0);
                            armijo_accepted = (armijo_ok || exact_ok || noise_floor_ok || converged_ok);
                            post_res_norm = cand_norm;
                            cached_res_norm = cand_norm;
                            state_valid = !plan.has_osdi;
                            return true;
                        }
                    }
                }
                return false;
            };

            double lambda = 1.0;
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
                if (has_best_cand) {
                    std::copy(s.best_cand.begin(), s.best_cand.end(), x.begin());
                    if (auto d = evaluate_residual_and_jacobian(
                            plan, problem, gmin, x, iter + 1u, false, true, s, ptc_gdiag, ptc_x_prev);
                        !d.ok()) {
                        return d;
                    }
                    post_res_norm = scaled_residual_norm(plan, s.res, x, opts);
                    cached_res_norm = post_res_norm;
                    state_valid = !plan.has_osdi;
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
        if (early_bail_on_stagnation) {
            if (!was_limited && (!armijo_accepted || post_res_norm > 0.98 * res_norm) && post_res_norm > 10.0) {
                ++stagnant_iters;
                if (stagnant_iters >= 8u) {
                    return Diagnostic::error(
                        StatusCode::NumericalFailure, "Newton Stage 1 stagnated; handing off to continuation");
                }
            } else {
                stagnant_iters = 0u;
            }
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

    out_report = NewtonReport{};
    thread_local NewtonScratch scratch;
    scratch.resize(dim, plan.pattern.nnz());
    auto save_fq = [&]() {
        if (problem.out_f != nullptr) *problem.out_f = scratch.f;
        if (problem.out_q != nullptr) *problem.out_q = scratch.q;
    };

    /* Stage 1: Direct physical Newton from caller guess (gmin = 0, source_scale = 1.0).
     * When continuation is enabled for DC/OP solves, cap Stage 1 and bail early on stagnation
     * so stiff circuits (e.g. ring51, ISCAS85 BSIM4) reach Gmin continuation promptly. */
    std::copy(in_out_x.begin(), in_out_x.end(), scratch.x_work.begin());
    const bool has_continuation =
        (problem.alpha == 0.0) && (opts.enable_gmin_stepping || opts.enable_source_stepping);
    const std::size_t stage1_cap =
        has_continuation ? std::min<std::size_t>(opts.max_iterations, 40u) : opts.max_iterations;
    const auto d1 = run_newton_stage(
        plan, linear_solver, problem, opts, 0.0, scratch.x_work, scratch, out_report,
        stage1_cap, 0.0, {}, nullptr, has_continuation);
    if (d1.ok()) {
        save_fq();
        std::copy(scratch.x_work.begin(), scratch.x_work.end(), in_out_x.begin());
        out_report.converged = true;
        out_report.final_gmin_siemens = 0.0;
        return Diagnostic::success();
    }
    if (d1.code == StatusCode::Unsupported || d1.code == StatusCode::InvalidArgument) {
        return d1;
    }

    /* Stage 1b: For DC/OP solves (alpha == 0) that fail immediately at x = 0 (<= 2 iterations,
     * e.g. ln(v(1)) or R='1k*v(200)' hitting domain/zero-divisor errors before sources are stamped),
     * retry direct physical Newton seeded from grounded independent voltage sources. */
    const bool is_tran_mode = (problem.mode == dae::AnalysisMode::Transient);
    if (problem.alpha == 0.0 && out_report.iterations <= 2u) {
        std::vector<double> x_seed = in_out_x;
        plan.seed_grounded_voltage_sources(x_seed, 1.0, is_tran_mode, problem.time_s);
        if (auto d = run_newton_stage(plan, linear_solver, problem, opts, 0.0, x_seed, scratch, out_report);
            d.ok()) {
            save_fq();
            in_out_x = std::move(x_seed);
            out_report.converged = true;
            out_report.final_gmin_siemens = 0.0;
            return Diagnostic::success();
        }
    }

    auto ramp_gmin_to_zero = [&](double start_gmin, std::vector<double>& xg, std::size_t max_stage_iters) -> bool {
        double g = start_gmin;
        double factor = 0.1;
        if (!run_newton_stage(plan, linear_solver, problem, opts, g, xg, scratch, out_report, max_stage_iters).ok()) {
            return false;
        }
        std::size_t gmin_iters = 0u;
        for (int step = 0; step < 60 && g > 1.0e-12; ++step) {
            if (gmin_iters > 900u) return false;
            const double g_next = std::max(1.0e-12, g * factor);
            std::vector<double> xc = xg;
            if (run_newton_stage(plan, linear_solver, problem, opts, g_next, xc, scratch, out_report,
                                 max_stage_iters, 0.0, {}, &gmin_iters).ok()) {
                xg = std::move(xc);
                g = g_next;
                factor = std::max(0.1, factor * factor);
            } else {
                factor = std::sqrt(factor);
                if (factor > 0.5625) return false;
            }
        }
        /* Mandatory exact physical gmin = 0 solve (ARCH-EQ-002). */
        return run_newton_stage(plan, linear_solver, problem, opts, 0.0, xg, scratch, out_report,
                                std::max<std::size_t>(opts.max_iterations, 60u)).ok();
    };

    /* Stage 2: Adaptive Gmin stepping (1e-2 -> 1e-12 -> mandatory physical gmin = 0). */
    if (opts.enable_gmin_stepping) {
        out_report.used_gmin_continuation = true;
        std::vector<double> xg = in_out_x;
        const std::size_t gmin_stage_cap = std::min<std::size_t>(opts.max_iterations, 50u);
        if (ramp_gmin_to_zero(1.0e-2, xg, gmin_stage_cap)) {
            save_fq();
            in_out_x = std::move(xg);
            out_report.converged = true;
            out_report.final_gmin_siemens = 0.0;
            return Diagnostic::success();
        }
    }

    /* Stage 3: Adaptive source stepping from 0 -> 1.0 with per-attempt iteration budget,
     * ending at exact source_scale = 1.0, gmin = 0 (ARCH-EQ-002). */
    if (opts.enable_source_stepping && problem.alpha == 0.0) {
        out_report.used_source_continuation = true;
        SourceScaleGuard guard{plan};
        const double assist_gmins[] = {0.0, 1.0e-9, 1.0e-6, 1.0e-3};
        const std::size_t src_stage_cap = std::min<std::size_t>(opts.max_iterations, 50u);
        for (double gmin_assist : assist_gmins) {
            std::size_t attempt_iters = 0u;
            std::vector<double> xs(dim, 0.0);
            plan.set_source_scale(0.0);
            if (!run_newton_stage(plan, linear_solver, problem, opts, gmin_assist, xs, scratch, out_report,
                                  src_stage_cap, 0.0, {}, &attempt_iters).ok()) {
                continue;
            }
            double sc = 0.0;
            double dsc = 0.1;
            bool ramp_ok = true;
            for (int step = 0; step < 64 && sc < 1.0 - 1.0e-12; ++step) {
                if (attempt_iters > 800u) {
                    ramp_ok = false;
                    break;
                }
                const double sc_next = std::min(1.0, sc + dsc);
                plan.set_source_scale(sc_next);
                std::vector<double> xc = xs;
                const std::size_t it_before = attempt_iters;
                if (run_newton_stage(plan, linear_solver, problem, opts, gmin_assist, xc, scratch, out_report,
                                     src_stage_cap, 0.0, {}, &attempt_iters).ok()) {
                    xs = std::move(xc);
                    sc = sc_next;
                    if (attempt_iters - it_before <= 8u) {
                        dsc = std::min(0.25, dsc * 1.5);
                    }
                } else {
                    dsc *= 0.5;
                    if (dsc < 1.0e-4) {
                        ramp_ok = false;
                        break;
                    }
                }
            }
            if (!ramp_ok || sc < 1.0 - 1.0e-12) continue;

            /* Mandatory physical final solve at exact source_scale = 1.0, gmin = 0.0 (ARCH-EQ-002). */
            plan.set_source_scale(1.0);
            bool polish_ok = (gmin_assist == 0.0)
                                 ? true
                                 : ramp_gmin_to_zero(gmin_assist, xs, src_stage_cap);
            if (polish_ok) {
                save_fq();
                in_out_x = std::move(xs);
                out_report.converged = true;
                out_report.final_gmin_siemens = 0.0;
                return Diagnostic::success();
            }
        }
    }

    /* Stage 4: Pseudo-Transient Continuation (PTC) for tough DC/OP circuits (alpha == 0.0).
     * Relaxes F(x) + (1/dt)*(Q(x)-Q(x_prev)) + (c_pseudo/dt)*(x-x_prev)_nodes = 0 to steady state,
     * then requires an exact physical Newton solve at alpha=0, gmin=0, c_pseudo=0 (ARCH-EQ-002). */
    if (opts.enable_source_stepping && problem.alpha == 0.0 && plan.node_unknown_count > 0) {
        constexpr double kPseudoCap = 1.0e-6;
        std::vector<double> x_ptc(dim, 0.0);
        plan.seed_grounded_voltage_sources(x_ptc, 1.0, is_tran_mode, problem.time_s);
        std::vector<double> q_prev(dim, 0.0);
        std::vector<double> ptc_hist(dim, 0.0);

        NewtonProblem prob_init = problem;
        prob_init.alpha = 0.0;
        prob_init.history = {};
        if (evaluate_residual_and_jacobian(
                plan, prob_init, 0.0, x_ptc, 0, plan.has_osdi, true, scratch).ok()) {
            q_prev = scratch.q;
            double dt = 1.0e-9;
            std::size_t ptc_iters = 0u;
            std::size_t ptc_failures = 0u;
            for (int step = 0; step < 120 && ptc_iters < 1000u && ptc_failures < 20u; ++step) {
                const double inv_dt = 1.0 / dt;
                for (std::uint32_t i = 0; i < dim; ++i) {
                    ptc_hist[i] = -inv_dt * q_prev[i];
                }
                NewtonProblem prob_ptc = problem;
                prob_ptc.alpha = inv_dt;
                prob_ptc.history = ptc_hist;

                std::vector<double> x_next = x_ptc;
                const std::size_t it_before = ptc_iters;
                const bool step_ok = run_newton_stage(
                    plan, linear_solver, prob_ptc, opts, 0.0, x_next, scratch, out_report,
                    35u, kPseudoCap * inv_dt, x_ptc, &ptc_iters).ok();
                if (!step_ok) {
                    ++ptc_failures;
                    dt *= 0.25;
                    if (dt < 1.0e-14) break;
                    continue;
                }

                std::vector<double> dx_step(dim, 0.0);
                for (std::uint32_t i = 0; i < dim; ++i) dx_step[i] = x_next[i] - x_ptc[i];
                const double change_norm = scaled_update_norm(plan, x_ptc, dx_step, opts);

                x_ptc.swap(x_next);
                if (!evaluate_residual_and_jacobian(
                        plan, prob_init, 0.0, x_ptc, 0, plan.has_osdi, true, scratch).ok()) {
                    break;
                }
                q_prev = scratch.q;

                if (dt >= 1.0e3 || (dt >= 1.0e-3 && change_norm < 1.0e-3)) {
                    break;
                }
                if (dt >= 1.0 && change_norm < 1.0e-2) {
                    std::vector<double> x_try = x_ptc;
                    if (run_newton_stage(plan, linear_solver, problem, opts, 0.0, x_try, scratch, out_report,
                                         std::max<std::size_t>(opts.max_iterations, 60u)).ok()) {
                        save_fq();
                        plan.rollback_all_trials();
                        in_out_x = std::move(x_try);
                        out_report.converged = true;
                        out_report.final_gmin_siemens = 0.0;
                        return Diagnostic::success();
                    }
                }
                if (ptc_iters - it_before <= 10u) {
                    dt = std::min(1.0e6, dt * 2.0);
                }
            }

            plan.rollback_all_trials();
            /* Mandatory exact physical solve at alpha = 0, gmin = 0, c_pseudo = 0 (ARCH-EQ-002). */
            if (run_newton_stage(plan, linear_solver, problem, opts, 0.0, x_ptc, scratch, out_report,
                                 std::max<std::size_t>(opts.max_iterations, 80u)).ok()) {
                save_fq();
                in_out_x = std::move(x_ptc);
                out_report.converged = true;
                out_report.final_gmin_siemens = 0.0;
                return Diagnostic::success();
            }
        }
    }

    out_report.converged = false;
    return Diagnostic::error(
        StatusCode::NumericalFailure, "Newton and continuation recovery failed to converge");
}

}  // namespace spice::solver
