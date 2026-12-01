#include "analysis/analyses.hpp"
#include "analysis/rf_steady_state.hpp"
#include "core/circuit.hpp"
#include "core/contracts.hpp"
#include "core/simd.hpp"
#include "core/types.hpp"
#include "devices/linear_devices.hpp"
#include "linalg/solver.hpp"
#include "solver/newton.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

volatile double g_sink = 0.0;

template <typename Fn>
double measure_us(int warmup, int iters, Fn&& fn) {
    for (int w = 0; w < warmup; ++w) fn();
    const auto t0 = Clock::now();
    for (int i = 0; i < iters; ++i) fn();
    const auto t1 = Clock::now();
    return std::chrono::duration<double, std::micro>(t1 - t0).count() / static_cast<double>(iters);
}

/* ==================== Scalar Reference Kernels ==================== */
void scalar_axpy(std::span<double> y, double a, std::span<const double> x) noexcept {
    for (std::size_t i = 0; i < y.size(); ++i) y[i] += a * x[i];
}

bool scalar_lc2(
    std::span<double> out, double a, std::span<const double> x, double b, std::span<const double> y) noexcept {
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double v = a * x[i] + b * y[i];
        if (!std::isfinite(v)) return false;
        out[i] = v;
    }
    return true;
}

double scalar_dot(std::span<const double> a, std::span<const double> b) noexcept {
    double s = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) s += a[i] * b[i];
    return s;
}

double scalar_res_norm(
    std::span<const double> res, std::span<const double> x, std::size_t n_nodes,
    double iabstol, double vabstol, double reltol) noexcept {
    double worst = 0.0;
    for (std::size_t i = 0; i < res.size(); ++i) {
        if (!std::isfinite(res[i])) return std::numeric_limits<double>::infinity();
        const double abstol = (i < n_nodes) ? iabstol : vabstol;
        const double scale = abstol + reltol * std::max(1.0, std::abs(x[i]));
        worst = std::max(worst, std::abs(res[i]) / scale);
    }
    return worst;
}

void scalar_exp(std::span<double> out, std::span<const double> x) noexcept {
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = std::exp(x[i]);
}

/* Plain scalar dense LU reference for apples-to-apples DenseLu speedup measurement. */
double scalar_dense_lu_solve(std::size_t n, std::vector<double> a, std::vector<double> b) noexcept {
    for (std::size_t k = 0; k < n; ++k) {
        std::size_t piv = k;
        double max_v = std::abs(a[k * n + k]);
        for (std::size_t r = k + 1; r < n; ++r) {
            const double v = std::abs(a[r * n + k]);
            if (v > max_v) {
                max_v = v;
                piv = r;
            }
        }
        if (piv != k) {
            for (std::size_t c = 0; c < n; ++c) std::swap(a[k * n + c], a[piv * n + c]);
            std::swap(b[k], b[piv]);
        }
        const double diag = a[k * n + k];
        for (std::size_t r = k + 1; r < n; ++r) {
            const double f = a[r * n + k] / diag;
            a[r * n + k] = f;
            for (std::size_t c = k + 1; c < n; ++c) a[r * n + c] -= f * a[k * n + c];
            b[r] -= f * b[k];
        }
    }
    for (std::size_t ii = n; ii-- > 0;) {
        double s = b[ii];
        for (std::size_t j = ii + 1; j < n; ++j) s -= a[ii * n + j] * b[j];
        b[ii] = s / a[ii * n + ii];
    }
    return b[0];
}

void bench_core_simd_kernels() {
    std::printf("\n=== 1. Core C++26 SIMD Kernels (N = 4096 doubles, 20,000 iters) ===\n");
    constexpr std::size_t N = 4096;
    constexpr int I = 20000;
    std::vector<double> x(N), y(N), out(N), ex(N);
    for (std::size_t i = 0; i < N; ++i) {
        x[i] = std::sin(0.01 * static_cast<double>(i + 1));
        y[i] = std::cos(0.02 * static_cast<double>(i + 1));
        ex[i] = -20.0 + 40.0 * (static_cast<double>(i) / static_cast<double>(N));
    }

    auto row = [](const char* name, double sc, double sm) {
        std::printf("  %-26s scalar=%7.3f us   simd=%7.3f us   speedup=%5.2fx\n",
                    name, sc, sm, sc / sm);
    };

    const double ax_sc = measure_us(10, I, [&] { scalar_axpy(y, 1.00001, x); g_sink = y[0]; });
    const double ax_sm = measure_us(10, I, [&] { spice::simd::axpy(y, 1.00001, x); g_sink = y[0]; });
    row("axpy (4x AVX2+FMA)", ax_sc, ax_sm);

    const double lc_sc = measure_us(10, I, [&] { g_sink = scalar_lc2(out, 1.0, x, 1e6, y) ? out[0] : -1.0; });
    const double lc_sm = measure_us(10, I, [&] { g_sink = spice::simd::linear_combine2(out, 1.0, x, 1e6, y) ? out[0] : -1.0; });
    row("linear_combine2 + finite", lc_sc, lc_sm);

    const double dt_sc = measure_us(10, I, [&] { g_sink = scalar_dot(x, y); });
    const double dt_sm = measure_us(10, I, [&] { g_sink = spice::simd::dot(x, y); });
    row("dot (4-acc AVX2+FMA)", dt_sc, dt_sm);

    const double rn_sc = measure_us(10, I, [&] { g_sink = scalar_res_norm(x, y, N / 2, 1e-12, 1e-10, 1e-8); });
    const double rn_sm = measure_us(10, I, [&] { g_sink = spice::simd::scaled_residual_inf_norm(x, y, N / 2, 1e-12, 1e-10, 1e-8); });
    row("scaled_residual_inf_norm", rn_sc, rn_sm);

    const double ex_sc = measure_us(10, 5000, [&] { scalar_exp(out, ex); g_sink = out[0]; });
    const double ex_sm = measure_us(10, 5000, [&] { spice::simd::exp_batch(out, ex); g_sink = out[0]; });
    row("exp_batch (<1 ULP AVX2)", ex_sc, ex_sm);
}

void bench_dense_lu() {
    std::printf("\n=== 2. DenseLu Factorization + Solve (C++26 MatrixView2D + Runtime AVX2+FMA) ===\n");
    for (const std::size_t n : {64u, 128u, 256u, 384u}) {
        spice::core::CscPattern pat{};
        pat.dimension = static_cast<std::uint32_t>(n);
        pat.col_ptr.push_back(0);
        std::vector<double> csc_vals;
        std::vector<double> dense_a(n * n, 0.0);
        csc_vals.reserve(n * n);
        for (std::size_t c = 0; c < n; ++c) {
            for (std::size_t r = 0; r < n; ++r) {
                const double v = (r == c)
                    ? (static_cast<double>(n) + 2.0)
                    : (0.15 * std::sin(static_cast<double>(r * 13 + c * 7 + 1)));
                pat.row_idx.push_back(static_cast<std::uint32_t>(r));
                csc_vals.push_back(v);
                dense_a[r * n + c] = v;
            }
            pat.col_ptr.push_back(pat.row_idx.size());
        }
        std::vector<double> rhs(n, 1.0), x(n, 0.0);
        std::unique_ptr<spice::linalg::RealLinearSolver> solver;
        (void)spice::linalg::create_real_solver(spice::linalg::BackendPreference::DenseLu, solver);
        (void)solver->analyze(pat);

        const int iters = (n == 64) ? 200 : (n == 128 ? 50 : (n == 256 ? 12 : 5));
        const double t_sc = measure_us(2, iters, [&] {
            g_sink = scalar_dense_lu_solve(n, dense_a, rhs);
        });
        const double t_sm = measure_us(2, iters, [&] {
            (void)solver->factor(csc_vals);
            (void)solver->solve(rhs, x);
            g_sink = x[0];
        });
        std::printf("  DenseLu %3zux%-3zu            scalar=%8.1f us   simd=%8.1f us   speedup=%5.2fx  (incl. CSC + berr)\n",
                    n, n, t_sc, t_sm, t_sc / t_sm);
    }
}

void bench_diode_bank_and_circuit() {
    std::printf("\n=== 3. Batched SOA SimdDiodeBank vs. Scalar Per-Device Loop (1,024 Diodes) ===\n");
    constexpr int kCount = 1024;
    spice::core::Circuit ckt{};
    ckt.name = "diode_array_1024";
    const auto gnd = spice::core::NodeId{0};
    const auto vdd = ckt.get_or_add_node("vdd");
    ckt.elements.push_back(spice::core::VoltageSourceSpec{"Vdd", vdd, gnd, 5.0, {1.0, 0.0}, std::nullopt});
    for (int k = 0; k < kCount; ++k) {
        const auto nk = ckt.get_or_add_node("n" + std::to_string(k));
        ckt.elements.push_back(spice::core::ResistorSpec{"R" + std::to_string(k), vdd, nk, 1000.0 + static_cast<double>(k)});
        spice::core::DiodeSpec ds{};
        ds.id = "D" + std::to_string(k);
        ds.p = nk;
        ds.n = gnd;
        ds.is_amps = 1.0e-14;
        ds.n_emission = 1.0;
        ds.vt_volts = 0.025851991;
        ds.tt_s = 2.0e-9;
        ckt.elements.push_back(ds);
    }

    spice::devices::CompiledPlan p_sc{}, p_sm{};
    (void)spice::devices::compile_circuit(ckt, p_sc, 1'000'000, false);
    (void)spice::devices::compile_circuit(ckt, p_sm, 1'000'000, true);

    const std::uint32_t dim = p_sc.unknown_count();
    const std::size_t nnz = p_sc.pattern.nnz();
    std::vector<double> x(dim, 0.72), f(dim), q(dim), g(nnz), c(nnz);
    x[0] = 5.0;
    spice::dae::EvalContext ctx{0.0, 300.15, spice::dae::AnalysisMode::Transient, x};
    spice::dae::StampTarget tgt{f, q, g, c};

    const double eval_sc = measure_us(10, 2000, [&] { (void)p_sc.evaluate_all(ctx, tgt); g_sink = f[1]; });
    const double eval_sm = measure_us(10, 2000, [&] { (void)p_sm.evaluate_all(ctx, tgt); g_sink = f[1]; });
    std::printf("  1024-Diode evaluate_all:   scalar=%7.2f us (%5.1f Mdev/s)  simd=%7.2f us (%5.1f Mdev/s)  speedup=%5.2fx\n",
                eval_sc, static_cast<double>(kCount) / eval_sc,
                eval_sm, static_cast<double>(kCount) / eval_sm,
                eval_sc / eval_sm);

    /* Full Newton OP with SuiteSparse KLU / Auto solver */
    std::unique_ptr<spice::linalg::RealLinearSolver> s_sc, s_sm;
    (void)spice::linalg::create_real_solver(spice::linalg::BackendPreference::Auto, s_sc);
    (void)spice::linalg::create_real_solver(spice::linalg::BackendPreference::Auto, s_sm);
    (void)s_sc->analyze(p_sc.pattern);
    (void)s_sm->analyze(p_sm.pattern);
    spice::solver::NewtonProblem prob{};
    spice::solver::NewtonOptions opts{};
    spice::solver::NewtonReport r_sc{}, r_sm{};
    const double op_sc = measure_us(2, 30, [&] {
        std::vector<double> sol(dim, 0.0);
        (void)spice::solver::solve_newton(p_sc, *s_sc, prob, opts, sol, r_sc);
        g_sink = sol[1];
    });
    const double op_sm = measure_us(2, 30, [&] {
        std::vector<double> sol(dim, 0.0);
        (void)spice::solver::solve_newton(p_sm, *s_sm, prob, opts, sol, r_sm);
        g_sink = sol[1];
    });
    std::printf("  1024-Diode full .OP solve: scalar=%7.1f us   simd=%7.1f us   speedup=%5.2fx  (iters=%zu)\n",
                op_sc, op_sm, op_sc / op_sm, r_sm.iterations);
}

void bench_mosfet_bank_and_cmos_chain() {
    std::printf("\n=== 4. Batched SOA SimdMosfetL1Bank vs. Scalar Dual6 (128x4 CMOS Block = 1,024 MOSFETs) ===\n");
    constexpr int kBanks = 128;
    constexpr int kDepth = 4;
    constexpr int kMos = kBanks * kDepth * 2;
    spice::core::Circuit ckt{};
    ckt.name = "cmos_block_1024";
    const auto gnd = spice::core::NodeId{0};
    const auto vdd = ckt.get_or_add_node("vdd");
    const auto vin = ckt.get_or_add_node("vin");
    ckt.elements.push_back(spice::core::VoltageSourceSpec{"Vdd", vdd, gnd, 1.8, {1.0, 0.0}, std::nullopt});
    spice::core::PulseWaveform pw{};
    pw.v1 = 0.0; pw.v2 = 1.8; pw.delay_s = 0.5e-9; pw.rise_s = 0.25e-9;
    pw.fall_s = 0.25e-9; pw.width_s = 2.0e-9; pw.period_s = 5.0e-9;
    ckt.elements.push_back(spice::core::VoltageSourceSpec{"Vin", vin, gnd, 0.0, {1.0, 0.0}, pw});

    for (int b = 0; b < kBanks; ++b) {
        spice::core::NodeId prev = vin;
        for (int st = 0; st < kDepth; ++st) {
            const std::string tag = std::to_string(b) + "_" + std::to_string(st);
            const auto out = ckt.get_or_add_node("n" + tag);
            spice::core::MosfetSpec mn{};
            mn.id = "Mn" + tag;
            mn.d = out; mn.g = prev; mn.s = gnd; mn.b = gnd;
            mn.is_pmos = false; mn.level = 1;
            mn.w_m = 2.0e-6; mn.l_m = 0.25e-6;
            mn.vth0_volts = 0.45; mn.kp_a_per_v2 = 150.0e-6;
            mn.gamma_v12 = 0.3; mn.phi_volts = 0.7; mn.lambda_per_v = 0.05;
            mn.cgso_f_per_m = 2.0e-10; mn.cgdo_f_per_m = 2.0e-10; mn.js_amps = 1.0e-14;

            spice::core::MosfetSpec mp = mn;
            mp.id = "Mp" + tag;
            mp.d = out; mp.g = prev; mp.s = vdd; mp.b = vdd;
            mp.is_pmos = true; mp.w_m = 4.0e-6; mp.kp_a_per_v2 = 75.0e-6;

            ckt.elements.push_back(mn);
            ckt.elements.push_back(mp);
            ckt.elements.push_back(spice::core::CapacitorSpec{"Cl" + tag, out, gnd, 20.0e-15, std::nullopt});
            prev = out;
        }
    }

    spice::devices::CompiledPlan p_sc{}, p_sm{};
    (void)spice::devices::compile_circuit(ckt, p_sc, 1'000'000, false);
    (void)spice::devices::compile_circuit(ckt, p_sm, 1'000'000, true);

    const std::uint32_t dim = p_sc.unknown_count();
    const std::size_t nnz = p_sc.pattern.nnz();
    std::vector<double> x(dim, 0.9), f(dim), q(dim), g(nnz), c(nnz);
    x[0] = 1.8;
    spice::dae::EvalContext ctx{0.0, 300.15, spice::dae::AnalysisMode::Transient, x};
    spice::dae::StampTarget tgt{f, q, g, c};

    const double eval_sc = measure_us(10, 1000, [&] { (void)p_sc.evaluate_all(ctx, tgt); g_sink = f[2]; });
    const double eval_sm = measure_us(10, 1000, [&] { (void)p_sm.evaluate_all(ctx, tgt); g_sink = f[2]; });
    std::printf("  1024-MOSFET evaluate_all:  scalar=%7.2f us (%5.1f Mdev/s)  simd=%7.2f us (%5.1f Mdev/s)  speedup=%5.2fx\n",
                eval_sc, static_cast<double>(kMos) / eval_sc,
                eval_sm, static_cast<double>(kMos) / eval_sm,
                eval_sc / eval_sm);

    /* Full Newton OP with SuiteSparse KLU / Auto solver */
    std::unique_ptr<spice::linalg::RealLinearSolver> s_sc, s_sm;
    (void)spice::linalg::create_real_solver(spice::linalg::BackendPreference::Auto, s_sc);
    (void)spice::linalg::create_real_solver(spice::linalg::BackendPreference::Auto, s_sm);
    (void)s_sc->analyze(p_sc.pattern);
    (void)s_sm->analyze(p_sm.pattern);
    spice::solver::NewtonProblem prob{};
    spice::solver::NewtonOptions opts{};
    spice::solver::NewtonReport r_sc{}, r_sm{};
    const double op_sc = measure_us(2, 20, [&] {
        std::vector<double> sol(dim, 0.0);
        (void)spice::solver::solve_newton(p_sc, *s_sc, prob, opts, sol, r_sc);
        g_sink = sol[dim - 1];
    });
    const double op_sm = measure_us(2, 20, [&] {
        std::vector<double> sol(dim, 0.0);
        (void)spice::solver::solve_newton(p_sm, *s_sm, prob, opts, sol, r_sm);
        g_sink = sol[dim - 1];
    });
    std::printf("  1024-MOSFET full .OP:      scalar=%7.1f us   simd=%7.1f us   speedup=%5.2fx  (iters=%zu)\n",
                op_sc, op_sm, op_sc / op_sm, r_sm.iterations);

    /* Full 60-step transient simulation on the 1,024-MOSFET block: Scalar Dual6 vs. SOA SIMD Bank (both with KLU). */
    spice::analysis::TransientOptions tr_opts{};
    tr_opts.stop_s = 3.0e-9;
    tr_opts.step_s = 50.0e-12;
    tr_opts.method = spice::analysis::IntegrationMethod::Trapezoidal;
    tr_opts.common.enable_audits = false;
    spice::analysis::TransientResult tr_sc{}, tr_sm{};
    const double tr_ms_sc = measure_us(1, 5, [&] {
        const auto d = spice::analysis::run_transient(p_sc, tr_opts, tr_sc);
        if (d.ok() && !tr_sc.samples.empty()) g_sink = tr_sc.samples.back().values[dim - 1];
    }) / 1000.0;
    const double tr_ms_sm = measure_us(1, 5, [&] {
        const auto d = spice::analysis::run_transient(p_sm, tr_opts, tr_sm);
        if (d.ok() && !tr_sm.samples.empty()) g_sink = tr_sm.samples.back().values[dim - 1];
    }) / 1000.0;
    std::printf("  1024-MOSFET 60-step .TRAN: scalar=%6.2f ms   simd=%6.2f ms   speedup=%5.2fx  (%zu steps)\n",
                tr_ms_sc, tr_ms_sm, tr_ms_sc / tr_ms_sm, tr_sm.samples.size());
}

void bench_harmonic_balance() {
    std::printf("\n=== 5. RF Harmonic Balance (.HB, H=15, 31 Fourier Modes, Nonlinear Diode Rectifier) ===\n");
    spice::core::Circuit ckt{};
    ckt.name = "hb_diode_rectifier";
    const auto gnd = spice::core::NodeId{0};
    const auto vin = ckt.get_or_add_node("vin");
    const auto vout = ckt.get_or_add_node("vout");
    spice::core::SineWaveform sw{};
    sw.offset = 0.0; sw.amplitude = 2.0; sw.freq_hz = 1.0e9;
    ckt.elements.push_back(spice::core::VoltageSourceSpec{"Vrf", vin, gnd, 0.0, {1.0, 0.0}, sw});
    ckt.elements.push_back(spice::core::ResistorSpec{"Rs", vin, vout, 50.0});
    spice::core::DiodeSpec ds{};
    ds.id = "D1"; ds.p = vout; ds.n = gnd;
    ds.is_amps = 1.0e-14; ds.n_emission = 1.0; ds.vt_volts = 0.025851991;
    ds.cjo_farads = 0.5e-12;
    ckt.elements.push_back(ds);
    ckt.elements.push_back(spice::core::ResistorSpec{"Rl", vout, gnd, 500.0});
    ckt.elements.push_back(spice::core::CapacitorSpec{"Cl", vout, gnd, 2.0e-12, std::nullopt});

    spice::devices::CompiledPlan hb_plan{};
    (void)spice::devices::compile_circuit(ckt, hb_plan);

    spice::analysis::HbOptions hb_opts{};
    hb_opts.fundamental_hz = 1.0e9;
    hb_opts.harmonics = 15;
    hb_opts.max_iterations = 50;
    hb_opts.common.enable_audits = false;
    spice::analysis::HbResult hb_res{};
    const double hb_ms = measure_us(2, 10, [&] {
        (void)spice::analysis::run_hb(hb_plan, hb_opts, hb_res);
        g_sink = hb_res.final_residual_norm;
    }) / 1000.0;
    std::printf("  Diode Mixer .HB (H=15, 31 modes, %u unknowns): %6.2f ms  (converged=%s, iters=%zu)\n",
                hb_plan.unknown_count() * 31u,
                hb_ms, hb_res.converged ? "true" : "false", hb_res.iterations);
}

}  // namespace

int main() {
    std::printf("================================================================================\n");
    std::printf("Spice V2 C++26 Benchmark Suite\n");
    std::printf("  Standard:   %.*s\n",
                static_cast<int>(spice::core::kCppStandardLabel.size()),
                spice::core::kCppStandardLabel.data());
    std::printf("  Contracts:  %.*s\n",
                static_cast<int>(spice::core::contracts::kContractsBackendName.size()),
                spice::core::contracts::kContractsBackendName.data());
    std::printf("  SIMD:       compile=%.*s (%zu lanes) | runtime=%.*s (%zu active lanes)\n",
                static_cast<int>(spice::simd::kSimdBackendName.size()),
                spice::simd::kSimdBackendName.data(),
                spice::simd::kDoubleLanes,
                static_cast<int>(spice::simd::runtime_isa_name().size()),
                spice::simd::runtime_isa_name().data(),
                spice::simd::runtime_double_lanes());
    std::printf("  Sparse LU:  %s\n", spice::linalg::klu_is_linked() ? "SuiteSparse KLU" : "Built-in SparseLu");
    std::printf("================================================================================\n");

    bench_core_simd_kernels();
    bench_dense_lu();
    bench_diode_bank_and_circuit();
    bench_mosfet_bank_and_cmos_chain();
    bench_harmonic_balance();
    std::printf("\nBenchmark suite complete (contract violations=%llu).\n",
                static_cast<unsigned long long>(spice::core::contracts::violation_count()));
    return 0;
}
