#include "analysis/rf_steady_state.hpp"

#include "solver/newton.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <memory>
#include <numbers>
#include <utility>
#include <vector>

namespace spice::analysis {

namespace {

using Complex = std::complex<double>;
using core::Diagnostic;
using core::StatusCode;
using dae::AnalysisMode;
using dae::EvalContext;
using dae::StampTarget;

/* Dense partial-pivoting linear solve A * x = b (row-major n x n). */
bool solve_dense_real(
    std::size_t n,
    std::vector<double> a,
    std::vector<double> b,
    std::vector<double>& out_x) {
    for (std::size_t k = 0; k < n; ++k) {
        std::size_t piv = k;
        double max_v = std::abs(a[k * n + k]);
        for (std::size_t i = k + 1u; i < n; ++i) {
            const double v = std::abs(a[i * n + k]);
            if (v > max_v) {
                max_v = v;
                piv = i;
            }
        }
        if (!std::isfinite(max_v) || max_v < 1.0e-18) return false;
        if (piv != k) {
            for (std::size_t j = k; j < n; ++j) std::swap(a[k * n + j], a[piv * n + j]);
            std::swap(b[k], b[piv]);
        }
        const double diag = a[k * n + k];
        for (std::size_t i = k + 1u; i < n; ++i) {
            const double f = a[i * n + k] / diag;
            a[i * n + k] = 0.0;
            for (std::size_t j = k + 1u; j < n; ++j) a[i * n + j] -= f * a[k * n + j];
            b[i] -= f * b[k];
        }
    }
    out_x.assign(n, 0.0);
    for (std::size_t ii = n; ii-- > 0;) {
        double s = b[ii];
        for (std::size_t j = ii + 1u; j < n; ++j) s -= a[ii * n + j] * out_x[j];
        out_x[ii] = s / a[ii * n + ii];
        if (!std::isfinite(out_x[ii])) return false;
    }
    return true;
}

double inf_norm(const std::vector<double>& v) noexcept {
    double m = 0.0;
    for (double x : v) m = std::max(m, std::abs(x));
    return m;
}

/* CSC SpMV: y = A * x */
void csc_matvec(
    const core::CscPattern& pat,
    std::span<const double> a_vals,
    std::span<const double> x,
    std::vector<double>& y) {
    y.assign(pat.dimension, 0.0);
    for (std::uint32_t c = 0; c < pat.dimension; ++c) {
        const double xc = x[c];
        if (xc == 0.0) continue;
        for (std::size_t k = pat.col_ptr[c]; k < pat.col_ptr[c + 1u]; ++k) {
            y[pat.row_idx[k]] += a_vals[k] * xc;
        }
    }
}

}  // namespace

/* ==================== 1. Harmonic Balance (.HB) ==================== */
Diagnostic run_hb(
    devices::CompiledPlan& plan,
    const HbOptions& opts,
    HbResult& out_result) {
    if (!std::isfinite(opts.fundamental_hz) || opts.fundamental_hz <= 0.0 || opts.harmonics == 0u) {
        return Diagnostic::error(StatusCode::InvalidArgument, ".HB requires positive fundamental_hz and harmonics >= 1");
    }
    if (!plan.tline_device_indices.empty()) {
        return Diagnostic::error(
            StatusCode::Unsupported, ".HB currently requires lumped/OSDI DAE devices (delay T-lines not yet supported in HB)");
    }

    const std::size_t n = plan.unknown_count();
    const std::size_t h_max = opts.harmonics;
    const std::size_t k_modes = 2u * h_max + 1u; /* [dc, cos1, sin1, ..., cosH, sinH] */
    const std::size_t n_hb = n * k_modes;
    if (n_hb > 1500u) {
        return Diagnostic::error(StatusCode::ResourceExhausted, ".HB dense Fourier-Newton budget exceeded (N*(2H+1) > 1500)");
    }

    const double omega0 = 2.0 * std::numbers::pi * opts.fundamental_hz;
    const double period = 1.0 / opts.fundamental_hz;

    /* Build exact collocation IFT (gamma: k_modes x k_modes), DFT (gamma_inv), and (Omega * gamma_inv). */
    std::vector<double> gamma(k_modes * k_modes, 0.0);
    std::vector<double> gamma_inv(k_modes * k_modes, 0.0);
    std::vector<double> omega_gamma_inv(k_modes * k_modes, 0.0);
    std::vector<double> times(k_modes, 0.0);

    for (std::size_t m = 0; m < k_modes; ++m) {
        const double th = 2.0 * std::numbers::pi * static_cast<double>(m) / static_cast<double>(k_modes);
        times[m] = period * static_cast<double>(m) / static_cast<double>(k_modes);

        gamma[m * k_modes + 0u] = 1.0;
        gamma_inv[0u * k_modes + m] = 1.0 / static_cast<double>(k_modes);

        for (std::size_t h = 1u; h <= h_max; ++h) {
            const std::size_t ic = 2u * h - 1u;
            const std::size_t is = 2u * h;
            const double c = std::cos(static_cast<double>(h) * th);
            const double s = std::sin(static_cast<double>(h) * th);
            gamma[m * k_modes + ic] = c;
            gamma[m * k_modes + is] = s;

            const double scale = 2.0 / static_cast<double>(k_modes);
            gamma_inv[ic * k_modes + m] = scale * c;
            gamma_inv[is * k_modes + m] = scale * s;

            /* d/dt (a_h cos + b_h sin) = (+h*w0*b_h) cos + (-h*w0*a_h) sin */
            const double hw = static_cast<double>(h) * omega0;
            omega_gamma_inv[ic * k_modes + m] = +hw * scale * s;
            omega_gamma_inv[is * k_modes + m] = -hw * scale * c;
        }
    }

    /* Seed DC harmonic from DC operating point. */
    std::vector<double> x_hat(n_hb, 0.0);
    {
        AnalysisCommonOptions op_opts = opts.common;
        op_opts.enable_audits = false;
        OpResult op{};
        if (run_op(plan, op_opts, op).ok()) {
            for (std::size_t i = 0; i < n; ++i) {
                x_hat[i * k_modes + 0u] = op.values[i];
            }
        }
    }

    const std::size_t nnz = plan.pattern.nnz();
    std::vector<std::vector<double>> x_t(k_modes, std::vector<double>(n, 0.0));
    std::vector<std::vector<double>> f_t(k_modes, std::vector<double>(n, 0.0));
    std::vector<std::vector<double>> q_t(k_modes, std::vector<double>(n, 0.0));
    std::vector<std::vector<double>> g_t(k_modes, std::vector<double>(nnz, 0.0));
    std::vector<std::vector<double>> c_t(k_modes, std::vector<double>(nnz, 0.0));

    auto eval_hb_residual = [&](const std::vector<double>& xh, std::vector<double>& out_r, bool need_jac) -> Diagnostic {
        for (std::size_t m = 0; m < k_modes; ++m) {
            for (std::size_t i = 0; i < n; ++i) {
                double v = 0.0;
                for (std::size_t k = 0; k < k_modes; ++k) {
                    v += gamma[m * k_modes + k] * xh[i * k_modes + k];
                }
                x_t[m][i] = v;
            }
            EvalContext ctx{times[m], 300.15, AnalysisMode::Transient, x_t[m]};
            StampTarget tgt{f_t[m], q_t[m], g_t[m], c_t[m]};
            if (auto d = plan.evaluate_all(ctx, tgt); !d.ok()) return d;
            (void)need_jac;
        }

        out_r.assign(n_hb, 0.0);
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t k = 0; k < k_modes; ++k) {
                double val = 0.0;
                for (std::size_t m = 0; m < k_modes; ++m) {
                    val += gamma_inv[k * k_modes + m] * f_t[m][i] +
                           omega_gamma_inv[k * k_modes + m] * q_t[m][i];
                }
                out_r[i * k_modes + k] = val;
            }
        }
        return Diagnostic::success();
    };

    std::vector<double> residual(n_hb, 0.0);
    if (auto d = eval_hb_residual(x_hat, residual, true); !d.ok()) return d;
    double res_norm = inf_norm(residual);

    std::vector<double> jac(n_hb * n_hb, 0.0);
    std::vector<double> neg_res(n_hb, 0.0);
    std::vector<double> dx(n_hb, 0.0);
    std::vector<double> x_trial(n_hb, 0.0);
    std::vector<double> r_trial(n_hb, 0.0);

    bool converged = (res_norm <= opts.residual_tol);
    std::size_t iter = 0;
    while (!converged && iter < opts.max_iterations) {
        ++iter;
        std::fill(jac.begin(), jac.end(), 0.0);

        /* Exact analytical Fourier-Newton Jacobian over CSC nonzeros:
         *   J_{(i, k1), (j, k2)} = sum_m (Gamma^-1[k1,m]*G_ij(t_m) + (Omega*Gamma^-1)[k1,m]*C_ij(t_m)) * Gamma[m,k2].
         */
        for (std::uint32_t col = 0; col < plan.unknown_count(); ++col) {
            for (std::size_t slot = plan.pattern.col_ptr[col]; slot < plan.pattern.col_ptr[col + 1u]; ++slot) {
                const std::uint32_t row = plan.pattern.row_idx[slot];
                for (std::size_t k1 = 0; k1 < k_modes; ++k1) {
                    const std::size_t r_idx = static_cast<std::size_t>(row) * k_modes + k1;
                    for (std::size_t k2 = 0; k2 < k_modes; ++k2) {
                        const std::size_t c_idx = static_cast<std::size_t>(col) * k_modes + k2;
                        double acc = 0.0;
                        for (std::size_t m = 0; m < k_modes; ++m) {
                            acc += (gamma_inv[k1 * k_modes + m] * g_t[m][slot] +
                                    omega_gamma_inv[k1 * k_modes + m] * c_t[m][slot]) *
                                   gamma[m * k_modes + k2];
                        }
                        jac[r_idx * n_hb + c_idx] += acc;
                    }
                }
            }
        }

        for (std::size_t i = 0; i < n_hb; ++i) neg_res[i] = -residual[i];
        if (!solve_dense_real(n_hb, jac, neg_res, dx)) {
            return Diagnostic::error(StatusCode::NumericalFailure, ".HB Fourier-Newton Jacobian is singular");
        }

        /* Clamp step for steep exponential devices and backtrack if needed. */
        double step_scale = 1.0;
        const double max_dx = inf_norm(dx);
        if (max_dx > 0.5) step_scale = 0.5 / max_dx;

        bool accepted = false;
        double trial_norm = res_norm;
        for (int ls = 0; ls < 12; ++ls) {
            for (std::size_t i = 0; i < n_hb; ++i) x_trial[i] = x_hat[i] + step_scale * dx[i];
            if (eval_hb_residual(x_trial, r_trial, true).ok()) {
                trial_norm = inf_norm(r_trial);
                if (trial_norm < res_norm || trial_norm <= opts.residual_tol) {
                    accepted = true;
                    break;
                }
            }
            step_scale *= 0.5;
        }
        if (!accepted) {
            /* Take damped step and continue to allow Newton basin entry. */
            for (std::size_t i = 0; i < n_hb; ++i) x_trial[i] = x_hat[i] + step_scale * dx[i];
            if (auto d = eval_hb_residual(x_trial, r_trial, true); !d.ok()) return d;
            trial_norm = inf_norm(r_trial);
        }

        x_hat.swap(x_trial);
        residual.swap(r_trial);
        res_norm = trial_norm;
        if (res_norm <= opts.residual_tol && step_scale * max_dx <= opts.update_tol) {
            converged = true;
        }
    }

    if (!converged) {
        return Diagnostic::error(StatusCode::NumericalFailure, ".HB failed to converge within max_iterations");
    }

    HbResult res{};
    res.converged = true;
    res.iterations = iter;
    res.fundamental_hz = opts.fundamental_hz;
    res.harmonics = h_max;
    res.final_residual_norm = res_norm;
    res.phasors.assign(n, std::vector<Complex>(h_max + 1u, Complex{0.0, 0.0}));
    for (std::size_t i = 0; i < n; ++i) {
        res.phasors[i][0] = Complex{x_hat[i * k_modes + 0u], 0.0};
        for (std::size_t h = 1u; h <= h_max; ++h) {
            const double a_h = x_hat[i * k_modes + (2u * h - 1u)];
            const double b_h = x_hat[i * k_modes + (2u * h)];
            res.phasors[i][h] = Complex{a_h, -b_h};
        }
    }
    res.waveform.reserve(k_modes);
    for (std::size_t m = 0; m < k_modes; ++m) {
        res.waveform.push_back(TransientSample{times[m], x_t[m]});
    }

    out_result = std::move(res);
    return Diagnostic::success();
}

/* ==================== 2. Driven Periodic Steady-State Shooting (.PSS) ==================== */
Diagnostic run_pss(
    devices::CompiledPlan& plan,
    const PssOptions& opts,
    PssResult& out_result) {
    if (!std::isfinite(opts.fundamental_hz) || opts.fundamental_hz <= 0.0 || opts.steps_per_period < 4u) {
        return Diagnostic::error(StatusCode::InvalidArgument, ".PSS requires positive fundamental_hz and steps_per_period >= 4");
    }
    if (!plan.tline_device_indices.empty()) {
        return Diagnostic::error(StatusCode::Unsupported, ".PSS shooting currently requires lumped/OSDI DAE devices");
    }

    const std::size_t n = plan.unknown_count();
    const double period = 1.0 / opts.fundamental_hz;
    const double h = period / static_cast<double>(opts.steps_per_period);
    const bool use_trap = (opts.method == IntegrationMethod::Trapezoidal);
    const double alpha = use_trap ? (2.0 / h) : (1.0 / h);

    std::unique_ptr<linalg::RealLinearSolver> lin_solver;
    if (auto d = linalg::create_real_solver(opts.common.backend, lin_solver); !d.ok()) return d;
    if (auto d = lin_solver->analyze(plan.pattern); !d.ok()) return d;

    /* Initialize x0 from DC operating point. */
    std::vector<double> x0(n, 0.0);
    {
        AnalysisCommonOptions op_opts = opts.common;
        op_opts.enable_audits = false;
        OpResult op{};
        if (run_op(plan, op_opts, op).ok()) x0 = std::move(op.values);
    }

    const std::size_t nnz = plan.pattern.nnz();
    std::vector<double> f_prev(n, 0.0), q_prev(n, 0.0), f_curr(n, 0.0), q_curr(n, 0.0);
    std::vector<double> g_prev(nnz, 0.0), c_prev(nnz, 0.0), g_curr(nnz, 0.0), c_curr(nnz, 0.0);
    std::vector<double> j_step(nnz, 0.0), history(n, 0.0), rhs_s(n, 0.0), col_out(n, 0.0);

    std::vector<TransientSample> traj;
    std::vector<double> monodromy(n * n, 0.0); /* Column-major: col c stored at sens[c][row] */
    std::vector<std::vector<double>> sens_prev(n, std::vector<double>(n, 0.0));
    std::vector<std::vector<double>> sens_curr(n, std::vector<double>(n, 0.0));

    auto shoot_one_period = [&](const std::vector<double>& x_start,
                                std::vector<double>& x_end,
                                bool compute_monodromy) -> Diagnostic {
        traj.clear();
        traj.reserve(opts.steps_per_period + 1u);

        std::vector<double> x_prev = x_start;
        {
            EvalContext ctx0{0.0, 300.15, AnalysisMode::Transient, x_prev};
            StampTarget tgt0{f_prev, q_prev, g_prev, c_prev};
            if (auto d = plan.evaluate_all(ctx0, tgt0); !d.ok()) return d;
            plan.commit_all_trials();
        }
        traj.push_back(TransientSample{0.0, x_prev});

        if (compute_monodromy) {
            for (std::size_t c = 0; c < n; ++c) {
                std::fill(sens_prev[c].begin(), sens_prev[c].end(), 0.0);
                sens_prev[c][c] = 1.0;
            }
        }

        std::vector<double> x_curr(n, 0.0);
        for (std::size_t step = 1u; step <= opts.steps_per_period; ++step) {
            const double t_curr = static_cast<double>(step) * h;
            if (use_trap) {
                for (std::size_t i = 0; i < n; ++i) history[i] = f_prev[i] - alpha * q_prev[i];
            } else {
                for (std::size_t i = 0; i < n; ++i) history[i] = -alpha * q_prev[i];
            }

            x_curr = x_prev;
            solver::NewtonProblem prob{};
            prob.time_s = t_curr;
            prob.mode = AnalysisMode::Transient;
            prob.alpha = alpha;
            prob.history = history;

            solver::NewtonReport nrep{};
            if (auto d = solver::solve_newton(plan, *lin_solver, prob, opts.common.newton_options, x_curr, nrep);
                !d.ok()) {
                plan.rollback_all_trials();
                return d;
            }

            EvalContext ctx_c{t_curr, 300.15, AnalysisMode::Transient, x_curr};
            StampTarget tgt_c{f_curr, q_curr, g_curr, c_curr};
            if (auto d = plan.evaluate_all(ctx_c, tgt_c); !d.ok()) {
                plan.rollback_all_trials();
                return d;
            }
            plan.commit_all_trials();

            if (compute_monodromy) {
                /* Exact tangent propagation: (G_k + alpha C_k) S_k = (alpha C_{k-1} [- G_{k-1}]) S_{k-1}. */
                for (std::size_t k = 0; k < nnz; ++k) j_step[k] = g_curr[k] + alpha * c_curr[k];
                if (auto d = lin_solver->factor(j_step); !d.ok()) return d;

                std::vector<double> rhs_mat(nnz, 0.0);
                if (use_trap) {
                    for (std::size_t k = 0; k < nnz; ++k) rhs_mat[k] = alpha * c_prev[k] - g_prev[k];
                } else {
                    for (std::size_t k = 0; k < nnz; ++k) rhs_mat[k] = alpha * c_prev[k];
                }

                for (std::size_t c = 0; c < n; ++c) {
                    csc_matvec(plan.pattern, rhs_mat, sens_prev[c], rhs_s);
                    if (auto d = lin_solver->solve(rhs_s, sens_curr[c]); !d.ok()) return d;
                }
                sens_prev.swap(sens_curr);
            }

            traj.push_back(TransientSample{t_curr, x_curr});
            x_prev.swap(x_curr);
            f_prev.swap(f_curr);
            q_prev.swap(q_curr);
            g_prev.swap(g_curr);
            c_prev.swap(c_curr);
        }

        x_end = x_prev;
        if (compute_monodromy) {
            for (std::size_t r = 0; r < n; ++r) {
                for (std::size_t c = 0; c < n; ++c) {
                    monodromy[r * n + c] = sens_prev[c][r];
                }
            }
        }
        return Diagnostic::success();
    };

    /* Do one warm-up cycle from DC OP so initial algebraic/reactive jump settles near limit cycle. */
    std::vector<double> x_end(n, 0.0);
    if (auto d = shoot_one_period(x0, x_end, false); !d.ok()) return d;
    x0 = x_end;

    bool converged = false;
    std::size_t iter = 0;
    double err_norm = 0.0;

    while (iter < opts.max_shooting_iterations) {
        ++iter;
        if (auto d = shoot_one_period(x0, x_end, true); !d.ok()) return d;

        std::vector<double> r_shoot(n, 0.0);
        for (std::size_t i = 0; i < n; ++i) r_shoot[i] = x_end[i] - x0[i];
        err_norm = inf_norm(r_shoot);
        if (err_norm <= opts.periodic_tol) {
            converged = true;
            break;
        }

        /* Solve (M - I) * dx0 = -(x(T) - x0). */
        std::vector<double> m_minus_i = monodromy;
        for (std::size_t i = 0; i < n; ++i) m_minus_i[i * n + i] -= 1.0;
        std::vector<double> neg_r(n, 0.0);
        for (std::size_t i = 0; i < n; ++i) neg_r[i] = -r_shoot[i];

        std::vector<double> dx0(n, 0.0);
        if (!solve_dense_real(n, std::move(m_minus_i), std::move(neg_r), dx0)) {
            return Diagnostic::error(StatusCode::NumericalFailure, ".PSS shooting Jacobian (M - I) is singular");
        }

        double scale = 1.0;
        const double max_dx = inf_norm(dx0);
        if (max_dx > 1.0) scale = 1.0 / max_dx;

        std::vector<double> x0_trial(n, 0.0);
        std::vector<double> x_end_trial(n, 0.0);
        bool step_ok = false;
        for (int ls = 0; ls < 8; ++ls) {
            for (std::size_t i = 0; i < n; ++i) x0_trial[i] = x0[i] + scale * dx0[i];
            if (shoot_one_period(x0_trial, x_end_trial, false).ok()) {
                double trial_err = 0.0;
                for (std::size_t i = 0; i < n; ++i) {
                    trial_err = std::max(trial_err, std::abs(x_end_trial[i] - x0_trial[i]));
                }
                if (trial_err < err_norm || trial_err <= opts.periodic_tol) {
                    x0.swap(x0_trial);
                    step_ok = true;
                    break;
                }
            }
            scale *= 0.5;
        }
        if (!step_ok) {
            for (std::size_t i = 0; i < n; ++i) x0[i] += scale * dx0[i];
        }
    }

    if (!converged) {
        return Diagnostic::error(StatusCode::NumericalFailure, ".PSS shooting did not converge within max_shooting_iterations");
    }

    PssResult res{};
    res.converged = true;
    res.shooting_iterations = iter;
    res.fundamental_hz = opts.fundamental_hz;
    res.periodicity_error = err_norm;
    res.waveform = std::move(traj);
    out_result = std::move(res);
    return Diagnostic::success();
}

namespace {

constexpr double kBoltzmannRf = 1.380649e-23;     /* J/K (exact SI 2019) */
constexpr double kElemChargeRf = 1.602176634e-19; /* C (exact SI 2019) */

/* Dense partial-pivoting complex linear solve A * x = b (row-major n x n). */
bool solve_dense_complex(
    std::size_t n,
    std::vector<Complex> a,
    std::vector<Complex> b,
    std::vector<Complex>& out_x) {
    for (std::size_t k = 0; k < n; ++k) {
        std::size_t piv = k;
        double max_v = std::abs(a[k * n + k]);
        for (std::size_t i = k + 1u; i < n; ++i) {
            const double v = std::abs(a[i * n + k]);
            if (v > max_v) {
                max_v = v;
                piv = i;
            }
        }
        if (!std::isfinite(max_v) || max_v < 1.0e-18) return false;
        if (piv != k) {
            for (std::size_t j = k; j < n; ++j) std::swap(a[k * n + j], a[piv * n + j]);
            std::swap(b[k], b[piv]);
        }
        const Complex diag = a[k * n + k];
        for (std::size_t i = k + 1u; i < n; ++i) {
            const Complex f = a[i * n + k] / diag;
            a[i * n + k] = {0.0, 0.0};
            for (std::size_t j = k + 1u; j < n; ++j) a[i * n + j] -= f * a[k * n + j];
            b[i] -= f * b[k];
        }
    }
    out_x.assign(n, Complex{0.0, 0.0});
    for (std::size_t ii = n; ii-- > 0;) {
        Complex s = b[ii];
        for (std::size_t j = ii + 1u; j < n; ++j) s -= a[ii * n + j] * out_x[j];
        out_x[ii] = s / a[ii * n + ii];
        if (!std::isfinite(out_x[ii].real()) || !std::isfinite(out_x[ii].imag())) return false;
    }
    return true;
}

struct ConversionMatrixData {
    std::size_t n{0};
    std::size_t h_max{0};
    std::size_t s_count{0}; /* 2*H + 1 */
    std::size_t dim{0};     /* n * s_count */
    std::vector<Complex> y_conv; /* Row-major dim x dim */
};

/*
 * Build exact frequency-domain conversion matrix Y_conv around a converged .HB steady state:
 *   Y_conv[(row*S + idx1), (col*S + idx2)] = G_hat(k1 - k2) + j*(w_s + k1*w_0)*C_hat(k1 - k2),
 * where sidebands k1, k2 run over [-H, +H] mapped to idx = k + H.
 */
Diagnostic build_conversion_matrix(
    devices::CompiledPlan& plan,
    const HbResult& hb,
    double small_signal_freq_hz,
    double temperature_k,
    ConversionMatrixData& out_cm) {
    if (!hb.converged || hb.fundamental_hz <= 0.0 || hb.harmonics == 0u) {
        return Diagnostic::error(StatusCode::InvalidArgument, "periodic small-signal analysis requires a converged .HB operating point");
    }
    const std::size_t n = plan.unknown_count();
    const std::size_t h_max = hb.harmonics;
    const std::size_t s_count = 2u * h_max + 1u;
    if (hb.waveform.size() != s_count) {
        return Diagnostic::error(StatusCode::InvalidArgument, ".HB waveform sample count does not match 2*H + 1");
    }
    const std::size_t dim = n * s_count;
    if (dim > 1500u) {
        return Diagnostic::error(StatusCode::ResourceExhausted, "conversion matrix budget exceeded (N*(2H+1) > 1500)");
    }
    if (!std::isfinite(small_signal_freq_hz) || small_signal_freq_hz < 0.0) {
        return Diagnostic::error(StatusCode::InvalidArgument, "small_signal_freq_hz must be finite and >= 0");
    }

    const std::size_t nnz = plan.pattern.nnz();
    std::vector<std::vector<double>> g_t(s_count, std::vector<double>(nnz, 0.0));
    std::vector<std::vector<double>> c_t(s_count, std::vector<double>(nnz, 0.0));
    std::vector<double> f_tmp(n, 0.0), q_tmp(n, 0.0);

    for (std::size_t m = 0; m < s_count; ++m) {
        if (hb.waveform[m].values.size() != n) {
            return Diagnostic::error(StatusCode::InvalidArgument, ".HB waveform unknown dimension mismatch");
        }
        EvalContext ctx{hb.waveform[m].time_s, temperature_k, AnalysisMode::Transient, hb.waveform[m].values};
        StampTarget tgt{f_tmp, q_tmp, g_t[m], c_t[m]};
        if (auto d = plan.evaluate_all(ctx, tgt); !d.ok()) return d;
    }

    /* Precompute DFT twiddle table W[delta_mod][m] = (1/S) * exp(-j * 2*pi * delta * m / S). */
    std::vector<std::vector<Complex>> twiddle(s_count, std::vector<Complex>(s_count));
    const double inv_s = 1.0 / static_cast<double>(s_count);
    for (std::size_t r = 0; r < s_count; ++r) {
        for (std::size_t m = 0; m < s_count; ++m) {
            const double ang = -2.0 * std::numbers::pi * static_cast<double>(r * m) * inv_s;
            twiddle[r][m] = Complex{inv_s * std::cos(ang), inv_s * std::sin(ang)};
        }
    }

    const double omega0 = 2.0 * std::numbers::pi * hb.fundamental_hz;
    const double omegas = 2.0 * std::numbers::pi * small_signal_freq_hz;

    out_cm.n = n;
    out_cm.h_max = h_max;
    out_cm.s_count = s_count;
    out_cm.dim = dim;
    out_cm.y_conv.assign(dim * dim, Complex{0.0, 0.0});

    std::vector<Complex> g_hat(s_count);
    std::vector<Complex> c_hat(s_count);
    const int h_int = static_cast<int>(h_max);
    const int s_int = static_cast<int>(s_count);

    for (std::uint32_t col = 0; col < plan.unknown_count(); ++col) {
        for (std::size_t slot = plan.pattern.col_ptr[col]; slot < plan.pattern.col_ptr[col + 1u]; ++slot) {
            const std::uint32_t row = plan.pattern.row_idx[slot];

            for (std::size_t r = 0; r < s_count; ++r) {
                Complex gs{0.0, 0.0};
                Complex cs{0.0, 0.0};
                for (std::size_t m = 0; m < s_count; ++m) {
                    gs += twiddle[r][m] * g_t[m][slot];
                    cs += twiddle[r][m] * c_t[m][slot];
                }
                g_hat[r] = gs;
                c_hat[r] = cs;
            }

            for (std::size_t idx1 = 0; idx1 < s_count; ++idx1) {
                const int k1 = static_cast<int>(idx1) - h_int;
                const double w_side = omegas + static_cast<double>(k1) * omega0;
                const std::size_t r_full = static_cast<std::size_t>(row) * s_count + idx1;
                for (std::size_t idx2 = 0; idx2 < s_count; ++idx2) {
                    const int k2 = static_cast<int>(idx2) - h_int;
                    int diff = (k1 - k2) % s_int;
                    if (diff < 0) diff += s_int;
                    const std::size_t r_mod = static_cast<std::size_t>(diff);
                    const std::size_t c_full = static_cast<std::size_t>(col) * s_count + idx2;
                    out_cm.y_conv[r_full * dim + c_full] +=
                        g_hat[r_mod] + Complex{0.0, w_side} * c_hat[r_mod];
                }
            }
        }
    }
    return Diagnostic::success();
}

std::vector<Complex> transpose_dense_complex(std::size_t dim, const std::vector<Complex>& m) {
    std::vector<Complex> mt(dim * dim);
    for (std::size_t r = 0; r < dim; ++r) {
        for (std::size_t c = 0; c < dim; ++c) {
            mt[c * dim + r] = m[r * dim + c];
        }
    }
    return mt;
}

double node_val_rf(const std::vector<double>& x, core::NodeId node) noexcept {
    if (auto u = devices::CompiledPlan::node_unknown(node)) return x[u->value];
    return 0.0;
}

}  // namespace

/* ==================== 3. Periodic Small-Signal AC (.PAC) ==================== */
Diagnostic run_pac(
    devices::CompiledPlan& plan,
    const HbResult& hb_operating_point,
    const PacOptions& opts,
    PacResult& out_result) {
    ConversionMatrixData cm{};
    if (auto d = build_conversion_matrix(plan, hb_operating_point, opts.small_signal_freq_hz, 300.15, cm); !d.ok()) {
        return d;
    }

    std::vector<Complex> rhs(cm.dim, Complex{0.0, 0.0});
    const std::size_t idx0 = cm.h_max; /* sideband k = 0 (at f_s) */
    bool found_src = false;
    for (const auto& elem : plan.circuit.elements) {
        if (const auto* v = std::get_if<core::VoltageSourceSpec>(&elem); v != nullptr && v->id == opts.input_source_id) {
            const auto br = plan.branch_unknowns.at(v->id);
            rhs[static_cast<std::size_t>(br.value) * cm.s_count + idx0] = Complex{1.0, 0.0};
            found_src = true;
            break;
        }
        if (const auto* i = std::get_if<core::CurrentSourceSpec>(&elem); i != nullptr && i->id == opts.input_source_id) {
            if (auto u = devices::CompiledPlan::node_unknown(i->p)) {
                rhs[static_cast<std::size_t>(u->value) * cm.s_count + idx0] -= Complex{1.0, 0.0};
            }
            if (auto u = devices::CompiledPlan::node_unknown(i->n)) {
                rhs[static_cast<std::size_t>(u->value) * cm.s_count + idx0] += Complex{1.0, 0.0};
            }
            found_src = true;
            break;
        }
    }
    if (!found_src) {
        return Diagnostic::error(StatusCode::InvalidArgument, ".PAC unknown independent source '" + opts.input_source_id + "'");
    }

    std::vector<Complex> sol;
    if (!solve_dense_complex(cm.dim, std::move(cm.y_conv), std::move(rhs), sol)) {
        return Diagnostic::error(StatusCode::NumericalFailure, ".PAC conversion matrix is singular");
    }

    PacResult res{};
    res.fundamental_hz = hb_operating_point.fundamental_hz;
    res.small_signal_freq_hz = opts.small_signal_freq_hz;
    res.sidebands.reserve(cm.s_count);
    const int h_int = static_cast<int>(cm.h_max);
    for (std::size_t idx = 0; idx < cm.s_count; ++idx) {
        const int k = static_cast<int>(idx) - h_int;
        PacSideband sb{};
        sb.sideband_index = k;
        sb.frequency_hz = opts.small_signal_freq_hz + static_cast<double>(k) * hb_operating_point.fundamental_hz;
        sb.values.resize(cm.n);
        for (std::size_t u = 0; u < cm.n; ++u) {
            sb.values[u] = sol[u * cm.s_count + idx];
        }
        res.sidebands.push_back(std::move(sb));
    }

    out_result = std::move(res);
    return Diagnostic::success();
}

/* ==================== 4. Periodic Transfer Function (.PXF) ==================== */
Diagnostic run_pxf(
    devices::CompiledPlan& plan,
    const HbResult& hb_operating_point,
    const PxfOptions& opts,
    PxfResult& out_result) {
    if (opts.out_p.value >= plan.circuit.nodes.size() || opts.out_n.value >= plan.circuit.nodes.size() ||
        opts.out_p == opts.out_n) {
        return Diagnostic::error(StatusCode::InvalidArgument, "invalid .PXF output port nodes");
    }
    const int h_int = static_cast<int>(hb_operating_point.harmonics);
    if (opts.output_sideband < -h_int || opts.output_sideband > h_int) {
        return Diagnostic::error(StatusCode::InvalidArgument, ".PXF output_sideband out of [-H, +H] range");
    }

    ConversionMatrixData cm{};
    if (auto d = build_conversion_matrix(plan, hb_operating_point, opts.small_signal_freq_hz, 300.15, cm); !d.ok()) {
        return d;
    }

    const std::size_t out_idx = static_cast<std::size_t>(opts.output_sideband + h_int);
    std::vector<Complex> e_out(cm.dim, Complex{0.0, 0.0});
    if (auto u = devices::CompiledPlan::node_unknown(opts.out_p)) {
        e_out[static_cast<std::size_t>(u->value) * cm.s_count + out_idx] = Complex{1.0, 0.0};
    }
    if (auto u = devices::CompiledPlan::node_unknown(opts.out_n)) {
        e_out[static_cast<std::size_t>(u->value) * cm.s_count + out_idx] = Complex{-1.0, 0.0};
    }

    std::vector<Complex> z;
    if (!solve_dense_complex(cm.dim, transpose_dense_complex(cm.dim, cm.y_conv), std::move(e_out), z)) {
        return Diagnostic::error(StatusCode::NumericalFailure, ".PXF adjoint conversion matrix is singular");
    }

    PxfResult res{};
    res.output_frequency_hz =
        opts.small_signal_freq_hz + static_cast<double>(opts.output_sideband) * hb_operating_point.fundamental_hz;

    for (const auto& elem : plan.circuit.elements) {
        if (const auto* v = std::get_if<core::VoltageSourceSpec>(&elem)) {
            const auto br = plan.branch_unknowns.at(v->id);
            for (std::size_t idx = 0; idx < cm.s_count; ++idx) {
                const int k_in = static_cast<int>(idx) - h_int;
                const Complex gain = z[static_cast<std::size_t>(br.value) * cm.s_count + idx];
                res.transfers.push_back(PxfSourceTransfer{
                    v->id,
                    k_in,
                    opts.small_signal_freq_hz + static_cast<double>(k_in) * hb_operating_point.fundamental_hz,
                    gain});
            }
        } else if (const auto* i = std::get_if<core::CurrentSourceSpec>(&elem)) {
            for (std::size_t idx = 0; idx < cm.s_count; ++idx) {
                const int k_in = static_cast<int>(idx) - h_int;
                Complex gain{0.0, 0.0};
                if (auto u = devices::CompiledPlan::node_unknown(i->p)) {
                    gain -= z[static_cast<std::size_t>(u->value) * cm.s_count + idx];
                }
                if (auto u = devices::CompiledPlan::node_unknown(i->n)) {
                    gain += z[static_cast<std::size_t>(u->value) * cm.s_count + idx];
                }
                res.transfers.push_back(PxfSourceTransfer{
                    i->id,
                    k_in,
                    opts.small_signal_freq_hz + static_cast<double>(k_in) * hb_operating_point.fundamental_hz,
                    gain});
            }
        }
    }

    out_result = std::move(res);
    return Diagnostic::success();
}

/* ==================== 5. Periodic Cyclostationary Noise (.PNOISE) ==================== */
Diagnostic run_pnoise(
    devices::CompiledPlan& plan,
    const HbResult& hb_operating_point,
    const PnoiseOptions& opts,
    PnoiseResult& out_result) {
    if (!std::isfinite(opts.temperature_k) || opts.temperature_k <= 0.0) {
        return Diagnostic::error(StatusCode::InvalidArgument, ".PNOISE temperature_k must be positive");
    }
    if (opts.out_p.value >= plan.circuit.nodes.size() || opts.out_n.value >= plan.circuit.nodes.size() ||
        opts.out_p == opts.out_n) {
        return Diagnostic::error(StatusCode::InvalidArgument, "invalid .PNOISE output port nodes");
    }
    const int h_int = static_cast<int>(hb_operating_point.harmonics);
    if (opts.output_sideband < -h_int || opts.output_sideband > h_int) {
        return Diagnostic::error(StatusCode::InvalidArgument, ".PNOISE output_sideband out of [-H, +H] range");
    }

    ConversionMatrixData cm{};
    if (auto d = build_conversion_matrix(plan, hb_operating_point, opts.small_signal_freq_hz, opts.temperature_k, cm);
        !d.ok()) {
        return d;
    }

    const std::size_t out_idx = static_cast<std::size_t>(opts.output_sideband + h_int);
    std::vector<Complex> e_out(cm.dim, Complex{0.0, 0.0});
    if (auto u = devices::CompiledPlan::node_unknown(opts.out_p)) {
        e_out[static_cast<std::size_t>(u->value) * cm.s_count + out_idx] = Complex{1.0, 0.0};
    }
    if (auto u = devices::CompiledPlan::node_unknown(opts.out_n)) {
        e_out[static_cast<std::size_t>(u->value) * cm.s_count + out_idx] = Complex{-1.0, 0.0};
    }

    std::vector<Complex> z;
    if (!solve_dense_complex(cm.dim, transpose_dense_complex(cm.dim, cm.y_conv), std::move(e_out), z)) {
        return Diagnostic::error(StatusCode::NumericalFailure, ".PNOISE adjoint conversion matrix is singular");
    }

    auto z_node = [&](core::NodeId node, std::size_t sb_idx) noexcept -> Complex {
        if (auto u = devices::CompiledPlan::node_unknown(node)) {
            return z[static_cast<std::size_t>(u->value) * cm.s_count + sb_idx];
        }
        return {0.0, 0.0};
    };

    double total_psd = 0.0;
    const double inv_s = 1.0 / static_cast<double>(cm.s_count);

    for (const auto& elem : plan.circuit.elements) {
        if (const auto* r = std::get_if<core::ResistorSpec>(&elem)) {
            if (r->ohms <= 0.0) continue;
            const double si = 4.0 * kBoltzmannRf * opts.temperature_k / r->ohms;
            double tf_sum = 0.0;
            for (std::size_t idx = 0; idx < cm.s_count; ++idx) {
                const Complex tf = z_node(r->p, idx) - z_node(r->n, idx);
                tf_sum += std::norm(tf);
            }
            total_psd += tf_sum * si;
        } else if (const auto* d = std::get_if<core::DiodeSpec>(&elem)) {
            /*
             * Exact cyclostationary shot-noise Parseval identity over the HB time grid:
             *   S_v,out = (1/S) * sum_m (2*q*|I_d(t_m)|) * |sum_{k=-H..+H} (Z_{p,k} - Z_{n,k}) * exp(-j*k*theta_m)|^2.
             * Guaranteed non-negative and reduces identically to stationary .NOISE when I_d(t) is constant.
             */
            const double nvt = d->n_emission * d->vt_volts;
            double diode_psd = 0.0;
            for (std::size_t m = 0; m < cm.s_count; ++m) {
                const double vd = node_val_rf(hb_operating_point.waveform[m].values, d->p) -
                                  node_val_rf(hb_operating_point.waveform[m].values, d->n);
                const double id = d->is_amps * std::expm1(std::min(vd / nvt, 80.0));
                const double si_m = 2.0 * kElemChargeRf * std::abs(id);

                const double theta_m = 2.0 * std::numbers::pi * static_cast<double>(m) * inv_s;
                Complex h_m{0.0, 0.0};
                for (std::size_t idx = 0; idx < cm.s_count; ++idx) {
                    const int k = static_cast<int>(idx) - h_int;
                    const double ang = -static_cast<double>(k) * theta_m;
                    const Complex tf = z_node(d->p, idx) - z_node(d->n, idx);
                    h_m += tf * Complex{std::cos(ang), std::sin(ang)};
                }
                diode_psd += inv_s * si_m * std::norm(h_m);
            }
            total_psd += diode_psd;
        }
    }

    PnoiseResult res{};
    res.output_frequency_hz =
        opts.small_signal_freq_hz + static_cast<double>(opts.output_sideband) * hb_operating_point.fundamental_hz;
    res.total_psd_v2_per_hz = std::max(0.0, total_psd);
    res.onoise_v_per_sqrt_hz = std::sqrt(res.total_psd_v2_per_hz);
    out_result = std::move(res);
    return Diagnostic::success();
}

/* ==================== 6. Autonomous Oscillator .PSS ==================== */
Diagnostic run_autonomous_pss(
    devices::CompiledPlan& plan,
    const AutonomousPssOptions& opts,
    AutonomousPssResult& out_result) {
    if (!std::isfinite(opts.initial_freq_hz) || opts.initial_freq_hz <= 0.0 || opts.steps_per_period < 8u) {
        return Diagnostic::error(
            StatusCode::InvalidArgument, "autonomous .PSS requires positive initial_freq_hz and steps_per_period >= 8");
    }
    const std::size_t n = plan.unknown_count();
    if (opts.phase_unknown_index >= n) {
        return Diagnostic::error(StatusCode::InvalidArgument, "autonomous .PSS phase_unknown_index out of range");
    }
    if (!plan.tline_device_indices.empty()) {
        return Diagnostic::error(StatusCode::Unsupported, "autonomous .PSS currently requires lumped/OSDI DAE devices");
    }

    const bool use_trap = (opts.method == IntegrationMethod::Trapezoidal);
    std::unique_ptr<linalg::RealLinearSolver> lin_solver;
    if (auto d = linalg::create_real_solver(opts.common.backend, lin_solver); !d.ok()) return d;
    if (auto d = lin_solver->analyze(plan.pattern); !d.ok()) return d;

    std::vector<double> x0(n, 0.0);
    if (!opts.initial_state.empty()) {
        if (opts.initial_state.size() != n) {
            return Diagnostic::error(StatusCode::InvalidArgument, "autonomous .PSS initial_state size mismatch");
        }
        x0 = opts.initial_state;
    } else {
        AnalysisCommonOptions op_opts = opts.common;
        op_opts.enable_audits = false;
        OpResult op{};
        if (run_op(plan, op_opts, op).ok()) x0 = std::move(op.values);
        x0[opts.phase_unknown_index] = opts.phase_target_value;
    }

    const std::size_t nnz = plan.pattern.nnz();
    std::vector<double> f_prev(n, 0.0), q_prev(n, 0.0), f_curr(n, 0.0), q_curr(n, 0.0);
    std::vector<double> g_prev(nnz, 0.0), c_prev(nnz, 0.0), g_curr(nnz, 0.0), c_curr(nnz, 0.0);
    std::vector<double> j_step(nnz, 0.0), history(n, 0.0), rhs_s(n, 0.0);
    std::vector<std::vector<double>> sens_prev(n, std::vector<double>(n, 0.0));
    std::vector<std::vector<double>> sens_curr(n, std::vector<double>(n, 0.0));

    auto shoot_period = [&](const std::vector<double>& x_start,
                            double period_s,
                            std::vector<double>& x_end,
                            std::vector<double>* out_monodromy,
                            std::vector<TransientSample>* out_traj) -> Diagnostic {
        if (!std::isfinite(period_s) || period_s <= 0.0) {
            return Diagnostic::error(StatusCode::NumericalFailure, "autonomous .PSS period became non-positive");
        }
        const double h = period_s / static_cast<double>(opts.steps_per_period);
        const double alpha = use_trap ? (2.0 / h) : (1.0 / h);
        const bool do_mono = (out_monodromy != nullptr);

        if (out_traj != nullptr) {
            out_traj->clear();
            out_traj->reserve(opts.steps_per_period + 1u);
        }

        std::vector<double> x_prev = x_start;
        {
            EvalContext ctx0{0.0, 300.15, AnalysisMode::Transient, x_prev};
            StampTarget tgt0{f_prev, q_prev, g_prev, c_prev};
            if (auto d = plan.evaluate_all(ctx0, tgt0); !d.ok()) return d;
            plan.commit_all_trials();
        }
        if (out_traj != nullptr) out_traj->push_back(TransientSample{0.0, x_prev});

        if (do_mono) {
            for (std::size_t c = 0; c < n; ++c) {
                std::fill(sens_prev[c].begin(), sens_prev[c].end(), 0.0);
                sens_prev[c][c] = 1.0;
            }
        }

        std::vector<double> x_curr(n, 0.0);
        for (std::size_t step = 1u; step <= opts.steps_per_period; ++step) {
            const double t_curr = static_cast<double>(step) * h;
            if (use_trap) {
                for (std::size_t i = 0; i < n; ++i) history[i] = f_prev[i] - alpha * q_prev[i];
            } else {
                for (std::size_t i = 0; i < n; ++i) history[i] = -alpha * q_prev[i];
            }

            x_curr = x_prev;
            solver::NewtonProblem prob{};
            prob.time_s = t_curr;
            prob.mode = AnalysisMode::Transient;
            prob.alpha = alpha;
            prob.history = history;

            solver::NewtonReport nrep{};
            if (auto d = solver::solve_newton(plan, *lin_solver, prob, opts.common.newton_options, x_curr, nrep);
                !d.ok()) {
                plan.rollback_all_trials();
                return d;
            }

            EvalContext ctx_c{t_curr, 300.15, AnalysisMode::Transient, x_curr};
            StampTarget tgt_c{f_curr, q_curr, g_curr, c_curr};
            if (auto d = plan.evaluate_all(ctx_c, tgt_c); !d.ok()) {
                plan.rollback_all_trials();
                return d;
            }
            plan.commit_all_trials();

            if (do_mono) {
                for (std::size_t k = 0; k < nnz; ++k) j_step[k] = g_curr[k] + alpha * c_curr[k];
                if (auto d = lin_solver->factor(j_step); !d.ok()) return d;

                std::vector<double> rhs_mat(nnz, 0.0);
                if (use_trap) {
                    for (std::size_t k = 0; k < nnz; ++k) rhs_mat[k] = alpha * c_prev[k] - g_prev[k];
                } else {
                    for (std::size_t k = 0; k < nnz; ++k) rhs_mat[k] = alpha * c_prev[k];
                }

                for (std::size_t c = 0; c < n; ++c) {
                    csc_matvec(plan.pattern, rhs_mat, sens_prev[c], rhs_s);
                    if (auto d = lin_solver->solve(rhs_s, sens_curr[c]); !d.ok()) return d;
                }
                sens_prev.swap(sens_curr);
            }

            if (out_traj != nullptr) out_traj->push_back(TransientSample{t_curr, x_curr});
            x_prev.swap(x_curr);
            f_prev.swap(f_curr);
            q_prev.swap(q_curr);
            g_prev.swap(g_curr);
            c_prev.swap(c_curr);
        }

        x_end = x_prev;
        if (do_mono) {
            out_monodromy->assign(n * n, 0.0);
            for (std::size_t r = 0; r < n; ++r) {
                for (std::size_t c = 0; c < n; ++c) {
                    (*out_monodromy)[r * n + c] = sens_prev[c][r];
                }
            }
        }
        return Diagnostic::success();
    };

    double period_s = 1.0 / opts.initial_freq_hz;
    const std::size_t n_aug = n + 1u;
    std::vector<double> x_end(n, 0.0);
    std::vector<double> monodromy;
    std::vector<TransientSample> traj;

    bool converged = false;
    std::size_t iter = 0;
    double err_norm = 0.0;

    while (iter < opts.max_shooting_iterations) {
        ++iter;
        if (auto d = shoot_period(x0, period_s, x_end, &monodromy, &traj); !d.ok()) return d;

        std::vector<double> r_aug(n_aug, 0.0);
        for (std::size_t i = 0; i < n; ++i) r_aug[i] = x_end[i] - x0[i];
        r_aug[n] = x0[opts.phase_unknown_index] - opts.phase_target_value;

        err_norm = inf_norm(r_aug);
        if (err_norm <= opts.periodic_tol) {
            converged = true;
            break;
        }

        /* Central finite-difference dx(T)/dT for the unknown oscillation period column. */
        const double d_t = std::max(1.0e-6 * period_s, 1.0e-15);
        std::vector<double> x_plus(n, 0.0), x_minus(n, 0.0);
        if (auto d = shoot_period(x0, period_s + d_t, x_plus, nullptr, nullptr); !d.ok()) return d;
        if (auto d = shoot_period(x0, period_s - d_t, x_minus, nullptr, nullptr); !d.ok()) return d;

        std::vector<double> jac(n_aug * n_aug, 0.0);
        for (std::size_t r = 0; r < n; ++r) {
            for (std::size_t c = 0; c < n; ++c) {
                jac[r * n_aug + c] = monodromy[r * n + c] - ((r == c) ? 1.0 : 0.0);
            }
            jac[r * n_aug + n] = (x_plus[r] - x_minus[r]) / (2.0 * d_t);
        }
        jac[n * n_aug + opts.phase_unknown_index] = 1.0;

        std::vector<double> neg_r(n_aug, 0.0);
        for (std::size_t i = 0; i < n_aug; ++i) neg_r[i] = -r_aug[i];

        std::vector<double> delta(n_aug, 0.0);
        if (!solve_dense_real(n_aug, std::move(jac), std::move(neg_r), delta)) {
            return Diagnostic::error(
                StatusCode::NumericalFailure, "autonomous .PSS augmented shooting Jacobian is singular");
        }

        /* Damp large state or period jumps to stay on the non-trivial limit cycle. */
        double scale = 1.0;
        const double max_dt = std::abs(delta[n]);
        if (max_dt > 0.25 * period_s) scale = std::min(scale, (0.25 * period_s) / max_dt);
        double max_dx = 0.0;
        for (std::size_t i = 0; i < n; ++i) max_dx = std::max(max_dx, std::abs(delta[i]));
        if (max_dx > 1.0) scale = std::min(scale, 1.0 / max_dx);

        std::vector<double> x0_trial(n, 0.0);
        std::vector<double> x_end_trial(n, 0.0);
        bool accepted = false;
        for (int ls = 0; ls < 10; ++ls) {
            const double t_trial = period_s + scale * delta[n];
            if (t_trial > 0.0) {
                for (std::size_t i = 0; i < n; ++i) x0_trial[i] = x0[i] + scale * delta[i];
                if (shoot_period(x0_trial, t_trial, x_end_trial, nullptr, nullptr).ok()) {
                    double trial_err = std::abs(x0_trial[opts.phase_unknown_index] - opts.phase_target_value);
                    for (std::size_t i = 0; i < n; ++i) {
                        trial_err = std::max(trial_err, std::abs(x_end_trial[i] - x0_trial[i]));
                    }
                    if (trial_err < err_norm || trial_err <= opts.periodic_tol) {
                        x0.swap(x0_trial);
                        period_s = t_trial;
                        accepted = true;
                        break;
                    }
                }
            }
            scale *= 0.5;
        }
        if (!accepted) {
            const double t_trial = period_s + scale * delta[n];
            if (t_trial <= 0.0) {
                return Diagnostic::error(StatusCode::NumericalFailure, "autonomous .PSS period step failed");
            }
            for (std::size_t i = 0; i < n; ++i) x0[i] += scale * delta[i];
            period_s = t_trial;
        }
    }

    if (!converged) {
        return Diagnostic::error(
            StatusCode::NumericalFailure, "autonomous .PSS failed to converge within max_shooting_iterations");
    }

    AutonomousPssResult res{};
    res.converged = true;
    res.shooting_iterations = iter;
    res.period_s = period_s;
    res.oscillation_freq_hz = 1.0 / period_s;
    res.periodicity_error = err_norm;
    res.method = opts.method;
    res.monodromy = std::move(monodromy);
    res.waveform = std::move(traj);
    out_result = std::move(res);
    return Diagnostic::success();
}

/* ==================== 7. Periodic Loop-Gain Stability (.PSTB) ==================== */
Diagnostic run_pstb(
    devices::CompiledPlan& plan,
    const HbResult& hb_operating_point,
    const PstbOptions& opts,
    PstbResult& out_result) {
    if (opts.frequencies_hz.empty()) {
        return Diagnostic::error(StatusCode::InvalidArgument, ".PSTB requires at least one frequency");
    }
    const core::VoltageSourceSpec* probe = nullptr;
    for (const auto& elem : plan.circuit.elements) {
        if (const auto* v = std::get_if<core::VoltageSourceSpec>(&elem);
            v != nullptr && v->id == opts.probe_source_id) {
            probe = v;
            break;
        }
    }
    if (probe == nullptr) {
        return Diagnostic::error(
            StatusCode::InvalidArgument, ".PSTB probe source '" + opts.probe_source_id + "' not found (must be a V source)");
    }
    const auto probe_br = plan.branch_unknowns.at(probe->id);
    const auto probe_p = devices::CompiledPlan::node_unknown(probe->p);
    if (!probe_p.has_value()) {
        return Diagnostic::error(StatusCode::InvalidArgument, ".PSTB probe positive terminal must be non-ground");
    }

    PstbResult res{};
    res.fundamental_hz = hb_operating_point.fundamental_hz;
    res.points.reserve(opts.frequencies_hz.size());

    for (double f_s : opts.frequencies_hz) {
        if (!std::isfinite(f_s) || f_s < 0.0) {
            return Diagnostic::error(StatusCode::InvalidArgument, ".PSTB frequencies must be finite and >= 0");
        }
        ConversionMatrixData cm{};
        if (auto d = build_conversion_matrix(plan, hb_operating_point, f_s, 300.15, cm); !d.ok()) {
            return d;
        }
        const std::size_t idx0 = cm.h_max;
        const std::size_t row_br = static_cast<std::size_t>(probe_br.value) * cm.s_count + idx0;
        const std::size_t row_p = static_cast<std::size_t>(probe_p->value) * cm.s_count + idx0;

        std::vector<Complex> rhs_v(cm.dim, Complex{0.0, 0.0});
        std::vector<Complex> rhs_i(cm.dim, Complex{0.0, 0.0});
        rhs_v[row_br] = Complex{1.0, 0.0};
        rhs_i[row_p] = Complex{1.0, 0.0};

        std::vector<Complex> xv, xi;
        if (!solve_dense_complex(cm.dim, cm.y_conv, std::move(rhs_v), xv) ||
            !solve_dense_complex(cm.dim, std::move(cm.y_conv), std::move(rhs_i), xi)) {
            return Diagnostic::error(StatusCode::NumericalFailure, ".PSTB conversion matrix is singular");
        }

        const Complex a11 = xv[row_p];
        const Complex a12 = xi[row_p];
        const Complex a21 = xv[row_br];
        const Complex a22 = xi[row_br];
        const Complex delta = a11 * a22 - a12 * a21;
        const Complex num = a11 + a22 - 2.0 * delta;
        const Complex den = Complex{1.0, 0.0} - num;
        const Complex t_gain = (std::abs(den) > 1.0e-30) ? (num / den) : Complex{1.0e30, 0.0};

        const double mag_db = 20.0 * std::log10(std::max(std::abs(t_gain), 1.0e-30));
        const double phase_deg = std::arg(t_gain) * 180.0 / std::numbers::pi;
        res.points.push_back(PstbPoint{f_s, t_gain, mag_db, phase_deg});
    }

    for (std::size_t k = 1u; k < res.points.size(); ++k) {
        const auto& p0 = res.points[k - 1u];
        const auto& p1 = res.points[k];
        if (!res.unity_gain_freq_hz.has_value() && p0.magnitude_db >= 0.0 && p1.magnitude_db <= 0.0 &&
            p0.magnitude_db > p1.magnitude_db) {
            const double frac = p0.magnitude_db / (p0.magnitude_db - p1.magnitude_db);
            const double log_f = std::log10(std::max(p0.frequency_hz, 1.0e-30)) +
                                 frac * (std::log10(std::max(p1.frequency_hz, 1.0e-30)) -
                                         std::log10(std::max(p0.frequency_hz, 1.0e-30)));
            res.unity_gain_freq_hz = std::pow(10.0, log_f);
            double ph = p0.phase_deg + frac * (p1.phase_deg - p0.phase_deg);
            while (ph > 180.0) ph -= 360.0;
            while (ph < -180.0) ph += 360.0;
            res.phase_margin_deg = 180.0 + ph;
        }
    }

    out_result = std::move(res);
    return Diagnostic::success();
}

/* ==================== 8. Small-Signal Volterra Distortion (.DISTO) ==================== */
Diagnostic run_disto(
    devices::CompiledPlan& plan,
    const DistoOptions& opts,
    DistoResult& out_result) {
    if (!std::isfinite(opts.freq1_hz) || opts.freq1_hz <= 0.0 ||
        !std::isfinite(opts.input_amplitude) || opts.input_amplitude <= 0.0) {
        return Diagnostic::error(StatusCode::InvalidArgument, ".DISTO requires positive freq1_hz and input_amplitude");
    }
    if (opts.freq2_hz.has_value() && (!std::isfinite(*opts.freq2_hz) || *opts.freq2_hz <= 0.0)) {
        return Diagnostic::error(StatusCode::InvalidArgument, ".DISTO freq2_hz must be finite and positive");
    }
    if (opts.out_p.value >= plan.circuit.nodes.size() || opts.out_n.value >= plan.circuit.nodes.size() ||
        opts.out_p == opts.out_n) {
        return Diagnostic::error(StatusCode::InvalidArgument, ".DISTO invalid output port nodes");
    }

    const std::size_t n = plan.unknown_count();
    const std::size_t nnz = plan.pattern.nnz();

    /* 1. Compute DC operating point & linearize (G0, C0). */
    AnalysisCommonOptions op_opts = opts.common;
    op_opts.enable_audits = false;
    OpResult op{};
    if (auto d = run_op(plan, op_opts, op); !d.ok()) return d;
    const std::vector<double>& x_op = op.values;

    std::vector<double> f0(n, 0.0), q0(n, 0.0), g0(nnz, 0.0), c0(nnz, 0.0);
    {
        EvalContext ctx{0.0, opts.common.temperature_k, AnalysisMode::AcLinearize, x_op};
        StampTarget tgt{f0, q0, g0, c0};
        if (auto d = plan.evaluate_all(ctx, tgt); !d.ok()) return d;
    }

    /* Build unit excitation RHS for input_source_id. */
    std::vector<Complex> b_in(n, Complex{0.0, 0.0});
    bool found_src = false;
    for (const auto& elem : plan.circuit.elements) {
        if (const auto* v = std::get_if<core::VoltageSourceSpec>(&elem); v != nullptr && v->id == opts.input_source_id) {
            b_in[plan.branch_unknowns.at(v->id).value] = Complex{1.0, 0.0};
            found_src = true;
            break;
        }
        if (const auto* i = std::get_if<core::CurrentSourceSpec>(&elem); i != nullptr && i->id == opts.input_source_id) {
            if (auto u = devices::CompiledPlan::node_unknown(i->p)) b_in[u->value] -= Complex{1.0, 0.0};
            if (auto u = devices::CompiledPlan::node_unknown(i->n)) b_in[u->value] += Complex{1.0, 0.0};
            found_src = true;
            break;
        }
    }
    if (!found_src) {
        return Diagnostic::error(StatusCode::InvalidArgument, ".DISTO unknown input source '" + opts.input_source_id + "'");
    }

    std::unique_ptr<linalg::ComplexLinearSolver> csolver;
    if (auto d = linalg::create_complex_solver(opts.common.backend, csolver); !d.ok()) return d;
    if (auto d = csolver->analyze(plan.pattern); !d.ok()) return d;

    std::vector<Complex> a_vals(nnz);
    auto solve_at = [&](double freq_hz, const std::vector<Complex>& rhs, std::vector<Complex>& sol) -> Diagnostic {
        const double omega = 2.0 * std::numbers::pi * freq_hz;
        for (std::size_t k = 0; k < nnz; ++k) a_vals[k] = Complex{g0[k], omega * c0[k]};
        plan.overwrite_frequency_dependent_ac(omega, a_vals);
        if (auto d = csolver->factor(a_vals); !d.ok()) return d;
        sol.assign(n, Complex{0.0, 0.0});
        return csolver->solve(rhs, sol);
    };

    /* Universal DAE evaluation helper around x_op (limiting disabled for smooth derivatives). */
    std::vector<double> x_tmp(n, 0.0), g_dum(nnz, 0.0), c_dum(nnz, 0.0);
    auto eval_fq = [&](const std::vector<double>& x, std::vector<double>& f_out, std::vector<double>& q_out) {
        f_out.assign(n, 0.0);
        q_out.assign(n, 0.0);
        std::fill(g_dum.begin(), g_dum.end(), 0.0);
        std::fill(c_dum.begin(), c_dum.end(), 0.0);
        EvalContext ctx{0.0, opts.common.temperature_k, AnalysisMode::AcLinearize, x};
        StampTarget tgt{f_out, q_out, g_dum, c_dum};
        return plan.evaluate_all(ctx, tgt);
    };

    /* Centered 2nd directional derivative D^2(F,Q)(x_op)[u, v] for real vectors u, v. */
    auto d2_real = [&](const std::vector<double>& u,
                       const std::vector<double>& v,
                       std::vector<double>& d2f,
                       std::vector<double>& d2q) -> Diagnostic {
        const double nu = inf_norm(u);
        const double nv = inf_norm(v);
        d2f.assign(n, 0.0);
        d2q.assign(n, 0.0);
        if (nu < 1.0e-30 || nv < 1.0e-30) return Diagnostic::success();
        const double eps_u = 1.0e-4 / nu;
        const double eps_v = 1.0e-4 / nv;
        std::vector<double> fpp, qpp, fpm, qpm, fmp, qmp, fmm, qmm;
        for (std::size_t i = 0; i < n; ++i) x_tmp[i] = x_op[i] + eps_u * u[i] + eps_v * v[i];
        if (auto d = eval_fq(x_tmp, fpp, qpp); !d.ok()) return d;
        for (std::size_t i = 0; i < n; ++i) x_tmp[i] = x_op[i] + eps_u * u[i] - eps_v * v[i];
        if (auto d = eval_fq(x_tmp, fpm, qpm); !d.ok()) return d;
        for (std::size_t i = 0; i < n; ++i) x_tmp[i] = x_op[i] - eps_u * u[i] + eps_v * v[i];
        if (auto d = eval_fq(x_tmp, fmp, qmp); !d.ok()) return d;
        for (std::size_t i = 0; i < n; ++i) x_tmp[i] = x_op[i] - eps_u * u[i] - eps_v * v[i];
        if (auto d = eval_fq(x_tmp, fmm, qmm); !d.ok()) return d;
        const double inv = 1.0 / (4.0 * eps_u * eps_v);
        for (std::size_t i = 0; i < n; ++i) {
            d2f[i] = (fpp[i] - fpm[i] - fmp[i] + fmm[i]) * inv;
            d2q[i] = (qpp[i] - qpm[i] - qmp[i] + qmm[i]) * inv;
        }
        return Diagnostic::success();
    };

    /* Centered 3rd directional derivative D^3(F,Q)(x_op)[u, v, w] for real vectors u, v, w via 8-point stencil. */
    auto d3_real = [&](const std::vector<double>& u,
                       const std::vector<double>& v,
                       const std::vector<double>& w,
                       std::vector<double>& d3f,
                       std::vector<double>& d3q) -> Diagnostic {
        const double nu = inf_norm(u);
        const double nv = inf_norm(v);
        const double nw = inf_norm(w);
        d3f.assign(n, 0.0);
        d3q.assign(n, 0.0);
        if (nu < 1.0e-30 || nv < 1.0e-30 || nw < 1.0e-30) return Diagnostic::success();
        const double eu = 2.0e-3 / nu;
        const double ev = 2.0e-3 / nv;
        const double ew = 2.0e-3 / nw;
        std::vector<double> ft, qt;
        const double inv = 1.0 / (8.0 * eu * ev * ew);
        for (int su : {1, -1}) {
            for (int sv : {1, -1}) {
                for (int sw : {1, -1}) {
                    const double sgn = static_cast<double>(su * sv * sw) * inv;
                    for (std::size_t i = 0; i < n; ++i) {
                        x_tmp[i] = x_op[i] + su * eu * u[i] + sv * ev * v[i] + sw * ew * w[i];
                    }
                    if (auto d = eval_fq(x_tmp, ft, qt); !d.ok()) return d;
                    for (std::size_t i = 0; i < n; ++i) {
                        d3f[i] += sgn * ft[i];
                        d3q[i] += sgn * qt[i];
                    }
                }
            }
        }
        return Diagnostic::success();
    };

    /* Bilinear D^2(F + j*w*Q)[U, V] for complex vectors U, V. */
    auto d2_complex = [&](double omega,
                          const std::vector<Complex>& U,
                          const std::vector<Complex>& V,
                          std::vector<Complex>& out) -> Diagnostic {
        std::vector<double> ur(n), ui(n), vr(n), vi(n);
        for (std::size_t i = 0; i < n; ++i) {
            ur[i] = U[i].real(); ui[i] = U[i].imag();
            vr[i] = V[i].real(); vi[i] = V[i].imag();
        }
        std::vector<double> f_rr, q_rr, f_ii, q_ii, f_ri, q_ri, f_ir, q_ir;
        if (auto d = d2_real(ur, vr, f_rr, q_rr); !d.ok()) return d;
        if (auto d = d2_real(ui, vi, f_ii, q_ii); !d.ok()) return d;
        if (auto d = d2_real(ur, vi, f_ri, q_ri); !d.ok()) return d;
        if (auto d = d2_real(ui, vr, f_ir, q_ir); !d.ok()) return d;
        out.resize(n);
        for (std::size_t i = 0; i < n; ++i) {
            const Complex df{f_rr[i] - f_ii[i], f_ri[i] + f_ir[i]};
            const Complex dq{q_rr[i] - q_ii[i], q_ri[i] + q_ir[i]};
            out[i] = df + Complex{0.0, omega} * dq;
        }
        return Diagnostic::success();
    };

    /* Trilinear D^3(F + j*w*Q)[U, V, W] for complex vectors U, V, W. */
    auto d3_complex = [&](double omega,
                          const std::vector<Complex>& U,
                          const std::vector<Complex>& V,
                          const std::vector<Complex>& W,
                          std::vector<Complex>& out) -> Diagnostic {
        std::vector<double> u_comp[2] = {std::vector<double>(n), std::vector<double>(n)};
        std::vector<double> v_comp[2] = {std::vector<double>(n), std::vector<double>(n)};
        std::vector<double> w_comp[2] = {std::vector<double>(n), std::vector<double>(n)};
        for (std::size_t i = 0; i < n; ++i) {
            u_comp[0][i] = U[i].real(); u_comp[1][i] = U[i].imag();
            v_comp[0][i] = V[i].real(); v_comp[1][i] = V[i].imag();
            w_comp[0][i] = W[i].real(); w_comp[1][i] = W[i].imag();
        }
        out.assign(n, Complex{0.0, 0.0});
        const Complex j_pow[4] = {{1.0, 0.0}, {0.0, 1.0}, {-1.0, 0.0}, {0.0, -1.0}};
        std::vector<double> df, dq;
        for (int a = 0; a < 2; ++a) {
            for (int b = 0; b < 2; ++b) {
                for (int c = 0; c < 2; ++c) {
                    const Complex coeff = j_pow[a + b + c];
                    if (auto d = d3_real(u_comp[a], v_comp[b], w_comp[c], df, dq); !d.ok()) return d;
                    for (std::size_t i = 0; i < n; ++i) {
                        out[i] += coeff * (Complex{df[i], 0.0} + Complex{0.0, omega} * dq[i]);
                    }
                }
            }
        }
        return Diagnostic::success();
    };

    auto read_out = [&](const std::vector<Complex>& x) noexcept -> Complex {
        Complex v{0.0, 0.0};
        if (auto u = devices::CompiledPlan::node_unknown(opts.out_p)) v += x[u->value];
        if (auto u = devices::CompiledPlan::node_unknown(opts.out_n)) v -= x[u->value];
        return v;
    };

    /* 2. Fundamental solution at f1: U1 = (A/2) * X1 */
    std::vector<Complex> x1;
    if (auto d = solve_at(opts.freq1_hz, b_in, x1); !d.ok()) return d;
    std::vector<Complex> u1(n);
    for (std::size_t i = 0; i < n; ++i) u1[i] = 0.5 * opts.input_amplitude * x1[i];

    /* 3. Second harmonic at 2*f1: L(2*w1) * U2 = -0.5 * D^2[U1, U1] */
    std::vector<Complex> nl2, rhs2(n), u2;
    if (auto d = d2_complex(2.0 * std::numbers::pi * 2.0 * opts.freq1_hz, u1, u1, nl2); !d.ok()) return d;
    for (std::size_t i = 0; i < n; ++i) rhs2[i] = -0.5 * nl2[i];
    if (auto d = solve_at(2.0 * opts.freq1_hz, rhs2, u2); !d.ok()) return d;

    /* 4. Third harmonic at 3*f1: L(3*w1) * U3 = -(D^2[U1, U2] + (1/6)*D^3[U1, U1, U1]) */
    const double w3 = 2.0 * std::numbers::pi * 3.0 * opts.freq1_hz;
    std::vector<Complex> nl3a, nl3b, rhs3(n), u3;
    if (auto d = d2_complex(w3, u1, u2, nl3a); !d.ok()) return d;
    if (auto d = d3_complex(w3, u1, u1, u1, nl3b); !d.ok()) return d;
    for (std::size_t i = 0; i < n; ++i) rhs3[i] = -(nl3a[i] + (1.0 / 6.0) * nl3b[i]);
    if (auto d = solve_at(3.0 * opts.freq1_hz, rhs3, u3); !d.ok()) return d;

    DistoResult res{};
    res.freq1_hz = opts.freq1_hz;
    res.h1_fundamental = 2.0 * read_out(u1);
    res.h2_second_harmonic = 2.0 * read_out(u2);
    res.h3_third_harmonic = 2.0 * read_out(u3);
    const double h1_mag = std::max(std::abs(res.h1_fundamental), 1.0e-30);
    res.hd2_ratio = std::abs(res.h2_second_harmonic) / h1_mag;
    res.hd3_ratio = std::abs(res.h3_third_harmonic) / h1_mag;
    res.hd2_db = 20.0 * std::log10(std::max(res.hd2_ratio, 1.0e-15));
    res.hd3_db = 20.0 * std::log10(std::max(res.hd3_ratio, 1.0e-15));

    /* 5. Optional 2-tone IM2 (f1+/-f2) and IM3 (2f1-f2, 2f2-f1) Volterra extraction. */
    if (opts.freq2_hz.has_value()) {
        const double f2 = *opts.freq2_hz;
        std::vector<Complex> x1b;
        if (auto d = solve_at(f2, b_in, x1b); !d.ok()) return d;
        std::vector<Complex> u1b(n), u1b_conj(n), u1_conj(n);
        for (std::size_t i = 0; i < n; ++i) {
            u1b[i] = 0.5 * opts.input_amplitude * x1b[i];
            u1b_conj[i] = std::conj(u1b[i]);
            u1_conj[i] = std::conj(u1[i]);
        }

        /* IM2+ at f1+f2: L(w1+w2) U_sum = -D^2[U1, U1b] */
        std::vector<Complex> nl_sum, rhs_sum(n), u_sum;
        if (auto d = d2_complex(2.0 * std::numbers::pi * (opts.freq1_hz + f2), u1, u1b, nl_sum); !d.ok()) return d;
        for (std::size_t i = 0; i < n; ++i) rhs_sum[i] = -nl_sum[i];
        if (auto d = solve_at(opts.freq1_hz + f2, rhs_sum, u_sum); !d.ok()) return d;
        res.im2_sum = 2.0 * read_out(u_sum);

        /* IM2- at f1-f2: L(w1-w2) U_diff = -D^2[U1, U1b*] */
        const double f_diff = opts.freq1_hz - f2;
        std::vector<Complex> nl_diff, rhs_diff(n), u_diff;
        if (auto d = d2_complex(2.0 * std::numbers::pi * f_diff, u1, u1b_conj, nl_diff); !d.ok()) return d;
        for (std::size_t i = 0; i < n; ++i) rhs_diff[i] = -nl_diff[i];
        if (auto d = solve_at(f_diff, rhs_diff, u_diff); !d.ok()) return d;
        res.im2_diff = 2.0 * read_out(u_diff);

        /* IM3 lower at 2*f1 - f2: L(2w1-w2) U_im3l = -(D^2[U2, U1b*] + D^2[U1, U_diff] + 0.5*D^3[U1, U1, U1b*]) */
        const double f_im3l = 2.0 * opts.freq1_hz - f2;
        const double w_im3l = 2.0 * std::numbers::pi * f_im3l;
        std::vector<Complex> m1, m2, m3, rhs_im3l(n), u_im3l;
        if (auto d = d2_complex(w_im3l, u2, u1b_conj, m1); !d.ok()) return d;
        if (auto d = d2_complex(w_im3l, u1, u_diff, m2); !d.ok()) return d;
        if (auto d = d3_complex(w_im3l, u1, u1, u1b_conj, m3); !d.ok()) return d;
        for (std::size_t i = 0; i < n; ++i) rhs_im3l[i] = -(m1[i] + m2[i] + 0.5 * m3[i]);
        if (auto d = solve_at(f_im3l, rhs_im3l, u_im3l); !d.ok()) return d;
        res.im3_lower = 2.0 * read_out(u_im3l);

        /* IM3 upper at 2*f2 - f1 */
        std::vector<Complex> nl2b, rhs2b(n), u2b;
        if (auto d = d2_complex(2.0 * std::numbers::pi * 2.0 * f2, u1b, u1b, nl2b); !d.ok()) return d;
        for (std::size_t i = 0; i < n; ++i) rhs2b[i] = -0.5 * nl2b[i];
        if (auto d = solve_at(2.0 * f2, rhs2b, u2b); !d.ok()) return d;

        std::vector<Complex> u_diff_conj(n);
        for (std::size_t i = 0; i < n; ++i) u_diff_conj[i] = std::conj(u_diff[i]);
        const double f_im3u = 2.0 * f2 - opts.freq1_hz;
        const double w_im3u = 2.0 * std::numbers::pi * f_im3u;
        std::vector<Complex> mu1, mu2, mu3, rhs_im3u(n), u_im3u;
        if (auto d = d2_complex(w_im3u, u2b, u1_conj, mu1); !d.ok()) return d;
        if (auto d = d2_complex(w_im3u, u1b, u_diff_conj, mu2); !d.ok()) return d;
        if (auto d = d3_complex(w_im3u, u1b, u1b, u1_conj, mu3); !d.ok()) return d;
        for (std::size_t i = 0; i < n; ++i) rhs_im3u[i] = -(mu1[i] + mu2[i] + 0.5 * mu3[i]);
        if (auto d = solve_at(f_im3u, rhs_im3u, u_im3u); !d.ok()) return d;
        res.im3_upper = 2.0 * read_out(u_im3u);
    }

    out_result = std::move(res);
    return Diagnostic::success();
}

/* ==================== 9. Floquet / PPV Oscillator Phase Noise ==================== */
Diagnostic run_oscillator_pnoise(
    devices::CompiledPlan& plan,
    const AutonomousPssResult& pss,
    const OscPnoiseOptions& opts,
    OscPnoiseResult& out_result) {
    if (!pss.converged || pss.period_s <= 0.0 || pss.waveform.size() < 4u) {
        return Diagnostic::error(StatusCode::InvalidArgument, "oscillator phase noise requires a converged autonomous .PSS result");
    }
    if (!std::isfinite(opts.temperature_k) || opts.temperature_k <= 0.0 || opts.offset_freqs_hz.empty()) {
        return Diagnostic::error(StatusCode::InvalidArgument, "oscillator phase noise requires positive temperature_k and offset_freqs_hz");
    }
    const std::size_t n = plan.unknown_count();
    const std::size_t m_steps = pss.waveform.size() - 1u;
    if (pss.monodromy.size() != n * n) {
        return Diagnostic::error(StatusCode::InvalidArgument, "autonomous .PSS result missing n x n monodromy matrix");
    }

    const double h = pss.period_s / static_cast<double>(m_steps);
    const bool use_trap = (pss.method == IntegrationMethod::Trapezoidal);
    const double alpha = use_trap ? (2.0 / h) : (1.0 / h);

    /* 1. Compute limit-cycle time derivative x_dot(0) = (x(h) - x(T-h)) / (2*h). */
    std::vector<double> xdot0(n, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        xdot0[i] = (pss.waveform[1u].values[i] - pss.waveform[m_steps - 1u].values[i]) / (2.0 * h);
    }
    if (inf_norm(xdot0) < 1.0e-18) {
        return Diagnostic::error(StatusCode::NumericalFailure, "autonomous .PSS limit cycle has zero velocity");
    }

    /* 2. Extract left Floquet eigenvector v1(0) of M^T for unity multiplier mu1 = 1 via shifted inverse iteration. */
    std::vector<double> mt_shifted(n * n, 0.0);
    constexpr double kShift = 1.0 + 1.0e-6;
    for (std::size_t r = 0; r < n; ++r) {
        for (std::size_t c = 0; c < n; ++c) {
            mt_shifted[r * n + c] = pss.monodromy[c * n + r] - ((r == c) ? kShift : 0.0);
        }
    }
    std::vector<double> v1_0 = xdot0;
    {
        double nrm = 0.0;
        for (double x : v1_0) nrm += x * x;
        nrm = std::sqrt(std::max(nrm, 1.0e-30));
        for (double& x : v1_0) x /= nrm;
    }
    for (int it = 0; it < 12; ++it) {
        std::vector<double> next_v;
        if (!solve_dense_real(n, mt_shifted, v1_0, next_v)) break;
        double nrm = 0.0;
        for (double x : next_v) nrm += x * x;
        if (nrm < 1.0e-30) break;
        nrm = std::sqrt(nrm);
        for (double& x : next_v) x /= nrm;
        v1_0.swap(next_v);
    }
    double dot0 = 0.0;
    for (std::size_t i = 0; i < n; ++i) dot0 += v1_0[i] * xdot0[i];
    if (!std::isfinite(dot0) || std::abs(dot0) < 1.0e-18) {
        return Diagnostic::error(StatusCode::NumericalFailure, "failed to normalize Floquet PPV eigenvector");
    }
    for (double& x : v1_0) x /= dot0;

    /* 3. Evaluate (G, C) at every grid point and propagate PPV backward around the cycle. */
    const std::size_t nnz = plan.pattern.nnz();
    std::vector<std::vector<double>> g_grid(m_steps + 1u, std::vector<double>(nnz, 0.0));
    std::vector<std::vector<double>> c_grid(m_steps + 1u, std::vector<double>(nnz, 0.0));
    std::vector<double> f_dum(n, 0.0), q_dum(n, 0.0);
    for (std::size_t m = 0; m <= m_steps; ++m) {
        EvalContext ctx{pss.waveform[m].time_s, opts.temperature_k, AnalysisMode::Transient, pss.waveform[m].values};
        StampTarget tgt{f_dum, q_dum, g_grid[m], c_grid[m]};
        if (auto d = plan.evaluate_all(ctx, tgt); !d.ok()) return d;
    }

    auto csc_to_dense_t = [&](const std::vector<double>& vals) {
        std::vector<double> mat(n * n, 0.0);
        for (std::uint32_t col = 0; col < plan.unknown_count(); ++col) {
            for (std::size_t k = plan.pattern.col_ptr[col]; k < plan.pattern.col_ptr[col + 1u]; ++k) {
                const std::uint32_t row = plan.pattern.row_idx[k];
                mat[static_cast<std::size_t>(col) * n + static_cast<std::size_t>(row)] += vals[k];
            }
        }
        return mat;
    };

    /* Backward adjoint propagation: v1(t_m) = J_prev^T * (J_curr^T)^(-1) * v1(t_{m+1});
       equation-space PPV w1(t_m) = alpha * (J_curr^T)^(-1) * v1(t_{m+1}) [units: 1/A]. */
    std::vector<std::vector<double>> w1_grid(m_steps, std::vector<double>(n, 0.0));
    std::vector<double> v_cur = v1_0;
    std::vector<double> j_curr(nnz, 0.0), j_prev(nnz, 0.0);

    for (std::size_t m = m_steps; m-- > 0;) {
        for (std::size_t k = 0; k < nnz; ++k) {
            j_curr[k] = g_grid[m + 1u][k] + alpha * c_grid[m + 1u][k];
            j_prev[k] = use_trap ? (alpha * c_grid[m][k] - g_grid[m][k]) : (alpha * c_grid[m][k]);
        }
        std::vector<double> y_adj;
        if (!solve_dense_real(n, csc_to_dense_t(j_curr), v_cur, y_adj)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "singular adjoint step matrix during PPV propagation");
        }
        for (std::size_t i = 0; i < n; ++i) {
            w1_grid[m][i] = alpha * y_adj[i];
        }
        const auto jp_t = csc_to_dense_t(j_prev);
        std::vector<double> v_next(n, 0.0);
        for (std::size_t r = 0; r < n; ++r) {
            double acc = 0.0;
            for (std::size_t c = 0; c < n; ++c) acc += jp_t[r * n + c] * y_adj[c];
            v_next[r] = acc;
        }
        v_cur.swap(v_next);
    }

    /* 4. Integrate scalar phase diffusion constant c = (1/M) * sum_m sum_k (0.5 * S_{i,1-sided}(t_m)) * (w1_p - w1_n)^2. */
    auto w1_node = [](const std::vector<double>& w, core::NodeId node) noexcept -> double {
        if (auto u = devices::CompiledPlan::node_unknown(node)) return w[u->value];
        return 0.0;
    };

    double c_sum = 0.0;
    std::vector<double> ppv_norms(m_steps, 0.0);
    std::vector<dae::NoiseSourceContribution> dev_noise;

    for (std::size_t m = 0; m < m_steps; ++m) {
        const auto& w = w1_grid[m];
        const auto& x_m = pss.waveform[m].values;
        double wnorm = 0.0;
        for (double v : w) wnorm += v * v;
        ppv_norms[m] = std::sqrt(wnorm);

        double inst_c = 0.0;
        for (const auto& elem : plan.circuit.elements) {
            if (const auto* r = std::get_if<core::ResistorSpec>(&elem)) {
                if (r->ohms <= 0.0) continue;
                const double s1 = 4.0 * kBoltzmannRf * opts.temperature_k / r->ohms;
                const double dw = w1_node(w, r->p) - w1_node(w, r->n);
                inst_c += 0.5 * s1 * dw * dw;
            } else if (const auto* d = std::get_if<core::DiodeSpec>(&elem)) {
                const double nvt = d->n_emission * d->vt_volts;
                const double vd = node_val_rf(x_m, d->p) - node_val_rf(x_m, d->n);
                const double id = d->is_amps * std::expm1(std::min(vd / nvt, 80.0));
                const double s1 = 2.0 * kElemChargeRf * std::abs(id);
                const double dw = w1_node(w, d->p) - w1_node(w, d->n);
                inst_c += 0.5 * s1 * dw * dw;
            }
        }
        /* Also collect device-reported white noise (e.g., OSDI / active devices). */
        dev_noise.clear();
        for (const auto& dev : plan.devices) {
            dev->evaluate_noise(pss.oscillation_freq_hz, opts.temperature_k, x_m, dev_noise);
        }
        for (const auto& ns : dev_noise) {
            if (!std::isfinite(ns.psd_a2_per_hz) || ns.psd_a2_per_hz <= 0.0) continue;
            const double wp = ns.n1.has_value() ? w[ns.n1->value] : 0.0;
            const double wn = ns.n2.has_value() ? w[ns.n2->value] : 0.0;
            inst_c += 0.5 * ns.psd_a2_per_hz * (wp - wn) * (wp - wn);
        }
        c_sum += inst_c;
    }

    const double c_scalar = c_sum / static_cast<double>(m_steps);
    const double f0 = pss.oscillation_freq_hz;
    const double corner = std::numbers::pi * f0 * f0 * c_scalar;

    OscPnoiseResult res{};
    res.oscillation_freq_hz = f0;
    res.phase_diffusion_c_s = c_scalar;
    res.corner_freq_hz = corner;
    res.ppv_norm_profile = std::move(ppv_norms);
    res.points.reserve(opts.offset_freqs_hz.size());

    for (double df : opts.offset_freqs_hz) {
        if (!std::isfinite(df) || df <= 0.0) {
            return Diagnostic::error(StatusCode::InvalidArgument, "oscillator phase noise offset_freqs_hz must be positive");
        }
        const double lin = (f0 * f0 * c_scalar) / (corner * corner + df * df);
        const double dbc = 10.0 * std::log10(std::max(lin, 1.0e-30));
        res.points.push_back(OscPnoisePoint{df, dbc, lin});
    }

    out_result = std::move(res);
    return Diagnostic::success();
}

/* ==================== 10. Circuit Envelope Following (.ENVELOPE) ==================== */
Diagnostic run_envelope(
    devices::CompiledPlan& plan,
    const EnvelopeOptions& opts,
    EnvelopeResult& out_result) {
    if (!std::isfinite(opts.carrier_hz) || opts.carrier_hz <= 0.0 || opts.harmonics == 0u ||
        !std::isfinite(opts.step_s) || opts.step_s <= 0.0 ||
        !std::isfinite(opts.stop_s) || opts.stop_s <= 0.0) {
        return Diagnostic::error(StatusCode::InvalidArgument, ".ENVELOPE requires positive carrier_hz, harmonics, step_s, stop_s");
    }
    const std::size_t n = plan.unknown_count();
    const std::size_t h_max = opts.harmonics;
    const std::size_t k_modes = 2u * h_max + 1u;
    const std::size_t n_hb = n * k_modes;
    if (n_hb > 1500u) {
        return Diagnostic::error(StatusCode::ResourceExhausted, ".ENVELOPE dense Fourier-Newton budget exceeded");
    }

    const double omega_c = 2.0 * std::numbers::pi * opts.carrier_hz;
    const double period_c = 1.0 / opts.carrier_hz;

    std::vector<double> gamma(k_modes * k_modes, 0.0);
    std::vector<double> gamma_inv(k_modes * k_modes, 0.0);
    std::vector<double> omega_gamma_inv(k_modes * k_modes, 0.0);
    std::vector<double> offsets(k_modes, 0.0);

    for (std::size_t m = 0; m < k_modes; ++m) {
        const double th = 2.0 * std::numbers::pi * static_cast<double>(m) / static_cast<double>(k_modes);
        offsets[m] = period_c * static_cast<double>(m) / static_cast<double>(k_modes);
        gamma[m * k_modes + 0u] = 1.0;
        gamma_inv[0u * k_modes + m] = 1.0 / static_cast<double>(k_modes);
        for (std::size_t h = 1u; h <= h_max; ++h) {
            const std::size_t ic = 2u * h - 1u;
            const std::size_t is = 2u * h;
            const double c = std::cos(static_cast<double>(h) * th);
            const double s = std::sin(static_cast<double>(h) * th);
            gamma[m * k_modes + ic] = c;
            gamma[m * k_modes + is] = s;
            const double sc = 2.0 / static_cast<double>(k_modes);
            gamma_inv[ic * k_modes + m] = sc * c;
            gamma_inv[is * k_modes + m] = sc * s;
            const double hw = static_cast<double>(h) * omega_c;
            omega_gamma_inv[ic * k_modes + m] = +hw * sc * s;
            omega_gamma_inv[is * k_modes + m] = -hw * sc * c;
        }
    }

    const std::size_t nnz = plan.pattern.nnz();
    std::vector<std::vector<double>> x_t(k_modes, std::vector<double>(n, 0.0));
    std::vector<std::vector<double>> f_t(k_modes, std::vector<double>(n, 0.0));
    std::vector<std::vector<double>> q_t(k_modes, std::vector<double>(n, 0.0));
    std::vector<std::vector<double>> g_t(k_modes, std::vector<double>(nnz, 0.0));
    std::vector<std::vector<double>> c_t(k_modes, std::vector<double>(nnz, 0.0));

    std::vector<double> x_hat(n_hb, 0.0);
    std::vector<double> q_hat_prev(n_hb, 0.0);
    std::vector<double> q_hat_curr(n_hb, 0.0);

    auto pack_phasors = [&](const std::vector<double>& xh) {
        std::vector<std::vector<Complex>> ph(n, std::vector<Complex>(h_max + 1u));
        for (std::size_t i = 0; i < n; ++i) {
            ph[i][0] = Complex{xh[i * k_modes + 0u], 0.0};
            for (std::size_t h = 1u; h <= h_max; ++h) {
                ph[i][h] = Complex{xh[i * k_modes + (2u * h - 1u)], -xh[i * k_modes + (2u * h)]};
            }
        }
        return ph;
    };

    auto solve_env_step = [&](double t_macro, double alpha_env) -> Diagnostic {
        auto eval_res = [&](const std::vector<double>& xh, std::vector<double>& r_out) -> Diagnostic {
            for (std::size_t m = 0; m < k_modes; ++m) {
                for (std::size_t i = 0; i < n; ++i) {
                    double v = 0.0;
                    for (std::size_t k = 0; k < k_modes; ++k) v += gamma[m * k_modes + k] * xh[i * k_modes + k];
                    x_t[m][i] = v;
                }
                EvalContext ctx{t_macro + offsets[m], opts.common.temperature_k, AnalysisMode::Transient, x_t[m]};
                StampTarget tgt{f_t[m], q_t[m], g_t[m], c_t[m]};
                if (auto d = plan.evaluate_all(ctx, tgt); !d.ok()) return d;
            }
            r_out.assign(n_hb, 0.0);
            for (std::size_t i = 0; i < n; ++i) {
                for (std::size_t k = 0; k < k_modes; ++k) {
                    double qh = 0.0, val = 0.0;
                    for (std::size_t m = 0; m < k_modes; ++m) {
                        qh += gamma_inv[k * k_modes + m] * q_t[m][i];
                        val += gamma_inv[k * k_modes + m] * f_t[m][i] + omega_gamma_inv[k * k_modes + m] * q_t[m][i];
                    }
                    q_hat_curr[i * k_modes + k] = qh;
                    r_out[i * k_modes + k] = val + alpha_env * (qh - q_hat_prev[i * k_modes + k]);
                }
            }
            return Diagnostic::success();
        };

        std::vector<double> residual(n_hb, 0.0), jac(n_hb * n_hb, 0.0), neg_r(n_hb, 0.0), dx(n_hb, 0.0);
        if (auto d = eval_res(x_hat, residual); !d.ok()) return d;
        for (std::size_t it = 0; it < opts.max_iterations; ++it) {
            if (inf_norm(residual) <= opts.residual_tol) return Diagnostic::success();
            std::fill(jac.begin(), jac.end(), 0.0);
            for (std::uint32_t col = 0; col < plan.unknown_count(); ++col) {
                for (std::size_t slot = plan.pattern.col_ptr[col]; slot < plan.pattern.col_ptr[col + 1u]; ++slot) {
                    const std::uint32_t row = plan.pattern.row_idx[slot];
                    for (std::size_t k1 = 0; k1 < k_modes; ++k1) {
                        const std::size_t r_idx = static_cast<std::size_t>(row) * k_modes + k1;
                        for (std::size_t k2 = 0; k2 < k_modes; ++k2) {
                            const std::size_t c_idx = static_cast<std::size_t>(col) * k_modes + k2;
                            double acc = 0.0;
                            for (std::size_t m = 0; m < k_modes; ++m) {
                                const double gi = gamma_inv[k1 * k_modes + m];
                                acc += (gi * g_t[m][slot] + (omega_gamma_inv[k1 * k_modes + m] + alpha_env * gi) * c_t[m][slot]) *
                                       gamma[m * k_modes + k2];
                            }
                            jac[r_idx * n_hb + c_idx] += acc;
                        }
                    }
                }
            }
            for (std::size_t i = 0; i < n_hb; ++i) neg_r[i] = -residual[i];
            if (!solve_dense_real(n_hb, jac, neg_r, dx)) {
                return Diagnostic::error(StatusCode::NumericalFailure, ".ENVELOPE Jacobian is singular");
            }
            double sc = 1.0;
            const double mdx = inf_norm(dx);
            if (mdx > 0.5) sc = 0.5 / mdx;
            for (std::size_t i = 0; i < n_hb; ++i) x_hat[i] += sc * dx[i];
            if (auto d = eval_res(x_hat, residual); !d.ok()) return d;
        }
        return (inf_norm(residual) <= opts.residual_tol * 10.0)
                   ? Diagnostic::success()
                   : Diagnostic::error(StatusCode::NumericalFailure, ".ENVELOPE step did not converge");
    };

    EnvelopeResult res{};
    res.carrier_hz = opts.carrier_hz;
    res.harmonics = h_max;

    /* Initial steady-state carrier slice at t = 0 (alpha_env = 0). */
    if (auto d = solve_env_step(0.0, 0.0); !d.ok()) return d;
    q_hat_prev = q_hat_curr;
    res.points.push_back(EnvelopePoint{0.0, pack_phasors(x_hat)});

    const std::size_t n_steps = static_cast<std::size_t>(std::ceil(opts.stop_s / opts.step_s - 1.0e-12));
    double t_prev = 0.0;
    for (std::size_t s = 1u; s <= n_steps; ++s) {
        const double t_curr = std::min(opts.stop_s, static_cast<double>(s) * opts.step_s);
        const double dt = t_curr - t_prev;
        if (dt <= 0.0) break;
        if (auto d = solve_env_step(t_curr, 1.0 / dt); !d.ok()) return d;
        q_hat_prev = q_hat_curr;
        res.points.push_back(EnvelopePoint{t_curr, pack_phasors(x_hat)});
        t_prev = t_curr;
    }

    out_result = std::move(res);
    return Diagnostic::success();
}

/* ==================== 11. Two-Tone Quasi-Periodic Harmonic Balance (.QPSS) ==================== */
Diagnostic run_qpss(
    devices::CompiledPlan& plan,
    const QpssOptions& opts,
    QpssResult& out_result) {
    if (!std::isfinite(opts.freq1_hz) || opts.freq1_hz <= 0.0 ||
        !std::isfinite(opts.freq2_hz) || opts.freq2_hz <= 0.0 ||
        opts.harmonics1 == 0u || opts.harmonics2 == 0u) {
        return Diagnostic::error(StatusCode::InvalidArgument, ".QPSS requires positive freq1_hz, freq2_hz, harmonics1, harmonics2");
    }
    const std::size_t n = plan.unknown_count();
    const std::size_t k1 = 2u * opts.harmonics1 + 1u;
    const std::size_t k2 = 2u * opts.harmonics2 + 1u;
    const std::size_t k_tot = k1 * k2;
    const std::size_t n_qp = n * k_tot;
    if (n_qp > 1800u) {
        return Diagnostic::error(StatusCode::ResourceExhausted, ".QPSS dense 2D Fourier-Newton budget exceeded");
    }

    /* Classify independent sources by tone frequency (tone1, tone2, or DC). */
    struct ToneSrc {
        std::string id;
        int tone{0}; /* 1 = freq1, 2 = freq2 */
        core::Waveform wf;
    };
    std::vector<ToneSrc> tone_sources;
    auto matches_f = [](double f, double target) {
        return std::abs(f - target) <= 1.0e-5 * std::max(1.0, target);
    };
    for (const auto& elem : plan.circuit.elements) {
        if (const auto* v = std::get_if<core::VoltageSourceSpec>(&elem); v && v->transient_waveform.has_value()) {
            if (const auto* s = std::get_if<core::SineWaveform>(&*v->transient_waveform)) {
                if (matches_f(s->freq_hz, opts.freq1_hz)) tone_sources.push_back(ToneSrc{v->id, 1, *v->transient_waveform});
                else if (matches_f(s->freq_hz, opts.freq2_hz)) tone_sources.push_back(ToneSrc{v->id, 2, *v->transient_waveform});
            }
        } else if (const auto* ci = std::get_if<core::CurrentSourceSpec>(&elem); ci && ci->transient_waveform.has_value()) {
            if (const auto* s = std::get_if<core::SineWaveform>(&*ci->transient_waveform)) {
                if (matches_f(s->freq_hz, opts.freq1_hz)) tone_sources.push_back(ToneSrc{ci->id, 1, *ci->transient_waveform});
                else if (matches_f(s->freq_hz, opts.freq2_hz)) tone_sources.push_back(ToneSrc{ci->id, 2, *ci->transient_waveform});
            }
        }
    }
    struct OverrideCleaner {
        devices::CompiledPlan& p;
        const std::vector<ToneSrc>& srcs;
        ~OverrideCleaner() {
            for (const auto& ts : srcs) (void)p.set_transient_source_override(ts.id, std::nullopt);
        }
    } cleaner{plan, tone_sources};

    /* Build 1D real Fourier transforms for each axis, then tensor product for 2D. */
    auto build_1d = [](std::size_t h_max, double omega,
                       std::vector<double>& g1, std::vector<double>& gi1, std::vector<double>& ogi1) {
        const std::size_t k = 2u * h_max + 1u;
        g1.assign(k * k, 0.0);
        gi1.assign(k * k, 0.0);
        ogi1.assign(k * k, 0.0);
        for (std::size_t m = 0; m < k; ++m) {
            const double th = 2.0 * std::numbers::pi * static_cast<double>(m) / static_cast<double>(k);
            g1[m * k + 0u] = 1.0;
            gi1[0u * k + m] = 1.0 / static_cast<double>(k);
            for (std::size_t h = 1u; h <= h_max; ++h) {
                const std::size_t ic = 2u * h - 1u, is = 2u * h;
                const double c = std::cos(static_cast<double>(h) * th);
                const double s = std::sin(static_cast<double>(h) * th);
                const double sc = 2.0 / static_cast<double>(k);
                g1[m * k + ic] = c;
                g1[m * k + is] = s;
                gi1[ic * k + m] = sc * c;
                gi1[is * k + m] = sc * s;
                const double hw = static_cast<double>(h) * omega;
                ogi1[ic * k + m] = +hw * sc * s;
                ogi1[is * k + m] = -hw * sc * c;
            }
        }
    };

    const double w1 = 2.0 * std::numbers::pi * opts.freq1_hz;
    const double w2 = 2.0 * std::numbers::pi * opts.freq2_hz;
    std::vector<double> g1, gi1, ogi1, g2, gi2, ogi2;
    build_1d(opts.harmonics1, w1, g1, gi1, ogi1);
    build_1d(opts.harmonics2, w2, g2, gi2, ogi2);

    std::vector<double> gamma(k_tot * k_tot, 0.0);
    std::vector<double> gamma_inv(k_tot * k_tot, 0.0);
    std::vector<double> omega_gamma_inv(k_tot * k_tot, 0.0);
    std::vector<double> t1_grid(k_tot, 0.0), t2_grid(k_tot, 0.0);

    for (std::size_t m1 = 0; m1 < k1; ++m1) {
        for (std::size_t m2 = 0; m2 < k2; ++m2) {
            const std::size_t m = m1 * k2 + m2;
            t1_grid[m] = (static_cast<double>(m1) / static_cast<double>(k1)) / opts.freq1_hz;
            t2_grid[m] = (static_cast<double>(m2) / static_cast<double>(k2)) / opts.freq2_hz;
            for (std::size_t f1 = 0; f1 < k1; ++f1) {
                for (std::size_t f2 = 0; f2 < k2; ++f2) {
                    const std::size_t f = f1 * k2 + f2;
                    gamma[m * k_tot + f] = g1[m1 * k1 + f1] * g2[m2 * k2 + f2];
                    gamma_inv[f * k_tot + m] = gi1[f1 * k1 + m1] * gi2[f2 * k2 + m2];
                    omega_gamma_inv[f * k_tot + m] =
                        ogi1[f1 * k1 + m1] * gi2[f2 * k2 + m2] + gi1[f1 * k1 + m1] * ogi2[f2 * k2 + m2];
                }
            }
        }
    }

    std::vector<double> x_hat(n_qp, 0.0);
    {
        AnalysisCommonOptions op_opts = opts.common;
        op_opts.enable_audits = false;
        OpResult op{};
        if (run_op(plan, op_opts, op).ok()) {
            for (std::size_t i = 0; i < n; ++i) x_hat[i * k_tot + 0u] = op.values[i];
        }
    }

    const std::size_t nnz = plan.pattern.nnz();
    std::vector<std::vector<double>> x_t(k_tot, std::vector<double>(n, 0.0));
    std::vector<std::vector<double>> f_t(k_tot, std::vector<double>(n, 0.0));
    std::vector<std::vector<double>> q_t(k_tot, std::vector<double>(n, 0.0));
    std::vector<std::vector<double>> g_t(k_tot, std::vector<double>(nnz, 0.0));
    std::vector<std::vector<double>> c_t(k_tot, std::vector<double>(nnz, 0.0));

    auto eval_qpss = [&](const std::vector<double>& xh, std::vector<double>& r_out) -> Diagnostic {
        for (std::size_t m = 0; m < k_tot; ++m) {
            for (const auto& ts : tone_sources) {
                const double tm = (ts.tone == 1) ? t1_grid[m] : t2_grid[m];
                if (auto d = plan.set_transient_source_override(ts.id, core::evaluate_waveform(ts.wf, tm)); !d.ok()) {
                    return d;
                }
            }
            for (std::size_t i = 0; i < n; ++i) {
                double v = 0.0;
                for (std::size_t k = 0; k < k_tot; ++k) v += gamma[m * k_tot + k] * xh[i * k_tot + k];
                x_t[m][i] = v;
            }
            EvalContext ctx{0.0, opts.common.temperature_k, AnalysisMode::Transient, x_t[m]};
            StampTarget tgt{f_t[m], q_t[m], g_t[m], c_t[m]};
            if (auto d = plan.evaluate_all(ctx, tgt); !d.ok()) return d;
        }
        r_out.assign(n_qp, 0.0);
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t k = 0; k < k_tot; ++k) {
                double val = 0.0;
                for (std::size_t m = 0; m < k_tot; ++m) {
                    val += gamma_inv[k * k_tot + m] * f_t[m][i] + omega_gamma_inv[k * k_tot + m] * q_t[m][i];
                }
                r_out[i * k_tot + k] = val;
            }
        }
        return Diagnostic::success();
    };

    std::vector<double> residual(n_qp, 0.0), jac(n_qp * n_qp, 0.0), neg_r(n_qp, 0.0), dx(n_qp, 0.0);
    if (auto d = eval_qpss(x_hat, residual); !d.ok()) return d;
    double res_norm = inf_norm(residual);
    bool converged = (res_norm <= opts.residual_tol);
    std::size_t iter = 0;

    while (!converged && iter < opts.max_iterations) {
        ++iter;
        std::fill(jac.begin(), jac.end(), 0.0);
        for (std::uint32_t col = 0; col < plan.unknown_count(); ++col) {
            for (std::size_t slot = plan.pattern.col_ptr[col]; slot < plan.pattern.col_ptr[col + 1u]; ++slot) {
                const std::uint32_t row = plan.pattern.row_idx[slot];
                for (std::size_t f1 = 0; f1 < k_tot; ++f1) {
                    const std::size_t r_idx = static_cast<std::size_t>(row) * k_tot + f1;
                    for (std::size_t f2 = 0; f2 < k_tot; ++f2) {
                        const std::size_t c_idx = static_cast<std::size_t>(col) * k_tot + f2;
                        double acc = 0.0;
                        for (std::size_t m = 0; m < k_tot; ++m) {
                            acc += (gamma_inv[f1 * k_tot + m] * g_t[m][slot] +
                                    omega_gamma_inv[f1 * k_tot + m] * c_t[m][slot]) *
                                   gamma[m * k_tot + f2];
                        }
                        jac[r_idx * n_qp + c_idx] += acc;
                    }
                }
            }
        }
        for (std::size_t i = 0; i < n_qp; ++i) neg_r[i] = -residual[i];
        if (!solve_dense_real(n_qp, jac, neg_r, dx)) {
            return Diagnostic::error(StatusCode::NumericalFailure, ".QPSS 2D Fourier-Newton Jacobian is singular");
        }
        double sc = 1.0;
        const double mdx = inf_norm(dx);
        if (mdx > 0.5) sc = 0.5 / mdx;
        for (std::size_t i = 0; i < n_qp; ++i) x_hat[i] += sc * dx[i];
        if (auto d = eval_qpss(x_hat, residual); !d.ok()) return d;
        res_norm = inf_norm(residual);
        converged = (res_norm <= opts.residual_tol);
    }
    if (!converged) {
        return Diagnostic::error(StatusCode::NumericalFailure, ".QPSS failed to converge within max_iterations");
    }

    /* Extract exact complex exponential coefficients X(h1, h2) for all 2D intermodulation tones
       via 2D complex DFT of x_t(m1, m2): X(h1, h2) = (1/(K1*K2)) * sum x_t * exp(-j*(h1*th1 + h2*th2)).
       Single-sided amplitude for non-DC tone (h1, h2) is 2 * X(h1, h2). */
    QpssResult res{};
    res.converged = true;
    res.iterations = iter;
    res.final_residual_norm = res_norm;

    const int h1_i = static_cast<int>(opts.harmonics1);
    const int h2_i = static_cast<int>(opts.harmonics2);
    const double inv_ktot = 1.0 / static_cast<double>(k_tot);

    for (int j1 = 0; j1 <= h1_i; ++j1) {
        const int j2_min = (j1 == 0) ? 0 : -h2_i;
        for (int j2 = j2_min; j2 <= h2_i; ++j2) {
            QpssTone tone{};
            tone.k1 = j1;
            tone.k2 = j2;
            tone.frequency_hz = static_cast<double>(j1) * opts.freq1_hz + static_cast<double>(j2) * opts.freq2_hz;
            tone.values.assign(n, Complex{0.0, 0.0});
            const double scale = (j1 == 0 && j2 == 0) ? inv_ktot : (2.0 * inv_ktot);
            for (std::size_t m1 = 0; m1 < k1; ++m1) {
                const double th1 = 2.0 * std::numbers::pi * static_cast<double>(m1) / static_cast<double>(k1);
                for (std::size_t m2 = 0; m2 < k2; ++m2) {
                    const double th2 = 2.0 * std::numbers::pi * static_cast<double>(m2) / static_cast<double>(k2);
                    const double ang = -(static_cast<double>(j1) * th1 + static_cast<double>(j2) * th2);
                    const Complex e = scale * Complex{std::cos(ang), std::sin(ang)};
                    const std::size_t m = m1 * k2 + m2;
                    for (std::size_t u = 0; u < n; ++u) tone.values[u] += x_t[m][u] * e;
                }
            }
            res.tones.push_back(std::move(tone));
        }
    }

    out_result = std::move(res);
    return Diagnostic::success();
}

}  // namespace spice::analysis
