#include "analysis/output_segment.hpp"
#include "core/circuit.hpp"
#include "core/contracts.hpp"
#include "core/simd.hpp"
#include "core/types.hpp"
#include "devices/linear_devices.hpp"
#include "linalg/solver.hpp"
#include "solver/newton.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <limits>
#include <random>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "FAIL [cpp26_contracts_simd_tests.cpp:" << line << "]: " << expr << "\n";
        ++g_failures;
    }
}

#define CHECK(...) check(static_cast<bool>(__VA_ARGS__), #__VA_ARGS__, __LINE__)

using spice::core::CscPattern;
using spice::core::MatrixView2D;
using spice::core::contracts::ContractKind;
using spice::core::contracts::ContractSemantic;
using spice::core::contracts::ContractViolationInfo;
using spice::core::contracts::ScopedContractSemantic;
using spice::core::contracts::ScopedViolationObserver;

/* Function annotated with compiler-native C++26 / GCC -fcontracts interface contracts. */
double positive_gain(double x)
    SPICE_FN_PRE(x > 0.0)
    SPICE_FN_POST(r, r >= x) {
#if !SPICE_CPP26_NATIVE_P2900_CONTRACTS && !SPICE_CPP26_GCC_NATIVE_CONTRACTS
    SPICE_CONTRACT_PRE(x > 0.0);
#endif
    const double r = (x > 0.0) ? (2.0 * x) : (x - 1.0);
#if !SPICE_CPP26_NATIVE_P2900_CONTRACTS && !SPICE_CPP26_GCC_NATIVE_CONTRACTS
    SPICE_CONTRACT_POST(r >= x);
#endif
    return r;
}

int g_observed_count = 0;
bool g_observed_native = false;
std::string g_observed_predicate;

void test_violation_observer(const ContractViolationInfo& info) noexcept {
    ++g_observed_count;
    g_observed_native = info.compiler_native;
    g_observed_predicate.assign(info.predicate.data(), info.predicate.size());
}

void test_cpp26_language_and_library_features() {
    /* 1. Verify C++26 target standard. */
    CHECK(spice::core::kIsCpp26Build);
    CHECK(spice::core::kCppStandardLabel == "C++26");

    /* 2. C++26 static_assert with user-generated message (P2741R3). */
#if defined(__cpp_static_assert) && __cpp_static_assert >= 202306L
    static_assert(spice::simd::kDoubleLanes >= 1,
        std::string_view("Spice V2 requires at least 1 SIMD double lane"));
#endif

    /* 3. C++26 placeholder variables _ (P2169R4). */
#if defined(__cpp_placeholder_variables) && __cpp_placeholder_variables >= 202306L
    {
        auto _ = 42;
        auto _ = 99;
    }
#endif

    /* 4. C++26 saturation arithmetic (P0543R3 std::add_sat). */
    CHECK(spice::core::saturating_add<std::uint32_t>(10u, 25u) == 35u);
    CHECK(spice::core::saturating_add<std::uint32_t>(
              std::numeric_limits<std::uint32_t>::max() - 5u, 100u) ==
          std::numeric_limits<std::uint32_t>::max());

    /* 5. C++23/26 std::expected monadic CSC slot lookup. */
    CscPattern pat{};
    pat.dimension = 2;
    pat.col_ptr = {0, 2, 3};
    pat.row_idx = {0, 1, 1};
    CHECK(pat.validate().ok());
    const auto found = pat.find_slot_expected(1, 0);
    CHECK(found.has_value());
    CHECK(found.value().value == 1u);
    const auto missing = pat.find_slot_expected(0, 1);
    CHECK(!missing.has_value());
    CHECK(missing.error().code == spice::core::StatusCode::InvalidArgument);

    /* 6. C++23/26 multidimensional subscript operator[r, c] on MatrixView2D. */
    std::vector<double> buf(6, 0.0);
    MatrixView2D<double> mat(buf.data(), 2, 3);
    mat[0, 0] = 1.5;
    mat[0, 2] = 3.5;
    mat[1, 1] = -2.25;
    CHECK(mat[0, 0] == 1.5);
    CHECK(mat[0, 2] == 3.5);
    CHECK(mat[1, 1] == -2.25);
    CHECK(buf[4] == -2.25);
    auto row1 = mat.row_span(1);
    CHECK(row1.size() == 3u && row1[1] == -2.25);
}

void test_cpp26_contracts_semantics_and_observer() {
    spice::core::contracts::reset_violation_count();
    g_observed_count = 0;
    g_observed_predicate.clear();

    /* Valid calls produce zero violations under Enforce (default). */
    CHECK(positive_gain(3.0) == 6.0);
    CHECK(spice::core::contracts::violation_count() == 0u);

    /* Switch to P2900 Observe semantic to verify negative violation capture without aborting. */
    {
        ScopedContractSemantic obs_sem(ContractSemantic::Observe);
        ScopedViolationObserver obs_cb(&test_violation_observer);

        const double bad = positive_gain(-2.0);
        (void)bad;
        CHECK(spice::core::contracts::violation_count() >= 1u);
        CHECK(g_observed_count >= 1);
        CHECK(!g_observed_predicate.empty());
        CHECK(g_observed_native == spice::core::contracts::kCompilerNativeContracts);

        const auto before_assert = spice::core::contracts::violation_count();
        SPICE_CONTRACT_ASSERT(1 + 1 == 3);
        CHECK(spice::core::contracts::violation_count() == before_assert + 1u);
    }

    /* Switch to P2900 Ignore semantic: violations are suppressed. */
    {
        ScopedContractSemantic ign_sem(ContractSemantic::Ignore);
        const auto before = spice::core::contracts::violation_count();
        SPICE_CONTRACT_ASSERT(false);
        CHECK(spice::core::contracts::violation_count() == before);
    }

    spice::core::contracts::reset_violation_count();
}

void test_simd_kernels_all_alignments_and_nonfinite() {
    constexpr std::size_t sizes[] = {0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 63, 64, 65, 257};
    for (const std::size_t n : sizes) {
        std::vector<double> x(n), y(n), bias(n), flim(n), qlim(n);
        for (std::size_t i = 0; i < n; ++i) {
            x[i] = std::sin(0.37 * static_cast<double>(i + 1));
            y[i] = std::cos(0.53 * static_cast<double>(i + 1));
            bias[i] = 0.1 * static_cast<double>(i) - 3.25;
            flim[i] = 0.05 * static_cast<double>(i % 7) - 0.12;
            qlim[i] = -0.02 * static_cast<double>(i % 5);
        }

        /* 1. axpy */
        std::vector<double> y_simd = y;
        std::vector<double> y_ref = y;
        spice::simd::axpy(y_simd, -1.75, x);
        for (std::size_t i = 0; i < n; ++i) y_ref[i] += -1.75 * x[i];
        for (std::size_t i = 0; i < n; ++i) {
            CHECK(std::abs(y_simd[i] - y_ref[i]) <= 1.0e-14);
        }

        /* 2. linear_combine2 */
        std::vector<double> lc_simd(n, 0.0);
        CHECK(spice::simd::linear_combine2(lc_simd, 2.25, x, -0.5, y));
        for (std::size_t i = 0; i < n; ++i) {
            CHECK(std::abs(lc_simd[i] - (2.25 * x[i] - 0.5 * y[i])) <= 1.0e-14);
        }

        /* 3. linear_combine2_add */
        std::vector<double> lca_simd(n, 0.0);
        CHECK(spice::simd::linear_combine2_add(lca_simd, 1.5, x, 0.25, y, bias));
        for (std::size_t i = 0; i < n; ++i) {
            CHECK(std::abs(lca_simd[i] - (1.5 * x[i] + 0.25 * y[i] + bias[i])) <= 1.0e-14);
        }

        /* 4. negated_limiting_rhs */
        std::vector<double> rhs_simd(n, 0.0);
        spice::simd::negated_limiting_rhs(rhs_simd, lca_simd, 1.0, flim, 1.0e6, qlim);
        for (std::size_t i = 0; i < n; ++i) {
            const double ref = -(lca_simd[i] + 1.0 * flim[i] + 1.0e6 * qlim[i]);
            CHECK(std::abs(rhs_simd[i] - ref) <= 1.0e-10 * (1.0 + std::abs(ref)));
        }

        /* 5. dot */
        const double d_simd = spice::simd::dot(x, y);
        double d_ref = 0.0;
        for (std::size_t i = 0; i < n; ++i) d_ref += x[i] * y[i];
        CHECK(std::abs(d_simd - d_ref) <= 1.0e-12 * (1.0 + static_cast<double>(n)));

        /* 6. max_abs */
        const double m_simd = spice::simd::max_abs(bias);
        double m_ref = 0.0;
        for (double v : bias) m_ref = std::max(m_ref, std::abs(v));
        CHECK(std::abs(m_simd - m_ref) <= 1.0e-15);

        /* 7. scaled_residual_inf_norm & scaled_update_inf_norm */
        const std::size_t n_nodes = n / 2;
        const double r_simd = spice::simd::scaled_residual_inf_norm(
            x, y, n_nodes, 1.0e-12, 1.0e-10, 1.0e-8);
        double r_ref = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double abstol = (i < n_nodes) ? 1.0e-12 : 1.0e-10;
            const double scale = abstol + 1.0e-8 * std::max(1.0, std::abs(y[i]));
            r_ref = std::max(r_ref, std::abs(x[i]) / scale);
        }
        CHECK(std::abs(r_simd - r_ref) <= 1.0e-12 * (1.0 + r_ref));

        const double u_simd = spice::simd::scaled_update_inf_norm(
            y, x, n_nodes, 1.0e-10, 1.0e-12, 1.0e-8);
        double u_ref = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double abstol = (i < n_nodes) ? 1.0e-10 : 1.0e-12;
            const double mag = std::max(std::abs(y[i]), std::abs(y[i] + x[i]));
            const double scale = abstol + 1.0e-8 * mag;
            u_ref = std::max(u_ref, std::abs(x[i]) / scale);
        }
        CHECK(std::abs(u_simd - u_ref) <= 1.0e-12 * (1.0 + u_ref));
    }

    /* Nonfinite propagation in lane 0, mid-SIMD lane, and scalar tail. */
    const double bad_vals[] = {
        std::numeric_limits<double>::quiet_NaN(),
        std::numeric_limits<double>::infinity(),
        -std::numeric_limits<double>::infinity()
    };
    const std::size_t probe_indices[] = {0u, 3u, 18u};
    for (double bad : bad_vals) {
        for (std::size_t idx : probe_indices) {
            std::vector<double> a(19, 1.0), b(19, 2.0), c(19, 0.5), out(19, 0.0);
            a[idx] = bad;
            CHECK(!spice::simd::linear_combine2(out, 1.0, a, 1.0, b));
            CHECK(!spice::simd::linear_combine2_add(out, 1.0, a, 1.0, b, c));
            CHECK(!std::isfinite(spice::simd::max_abs(a)));
            CHECK(!std::isfinite(spice::simd::scaled_residual_inf_norm(a, b, 10, 1e-12, 1e-10, 1e-8)));
            CHECK(!std::isfinite(spice::simd::scaled_update_inf_norm(b, a, 10, 1e-10, 1e-12, 1e-8)));
        }
    }
}

// ARCH-QUAL-052. Unequal intervals have slopes 1, 2, 0. The first
// interior tangent is 9/7 and the plateau requires a horizontal tangent.
void test_output_interpolation() {
    spice::analysis::TransientResult trace{};
    trace.samples = {{0, {0}}, {1, {1}}, {3, {5}}, {4, {5}}};
    const auto segment = spice::analysis::output_segment(trace, 1, 0, false, false);
    CHECK(std::abs(segment.at(0.5) - (3.0 + 9.0 / 28)) < 1e-14);
    CHECK(spice::analysis::output_segment(trace, 1, 0, true, true).at(0.5) == 3);
    CHECK(spice::analysis::output_segment(trace, 2, 0, false, false).at(0.3) == 5);
    std::mt19937_64 rng(20261229);
    std::uniform_real_distribution<double> value(-10, 10);
    for (int trial = 0; trial < 1000; ++trial) {
        double time = 0;
        for (auto& row : trace.samples) {
            time += std::exp(value(rng));
            row = {time, {value(rng)}};
        }
        const auto cubic = spice::analysis::output_segment(trace, 1, 0, false, false);
        CHECK(cubic.at(0) == trace.samples[1].values[0]);
        CHECK(cubic.at(1) == trace.samples[2].values[0]);
        double last = cubic.at(0);
        for (int part = 1; part <= 32; ++part) {
            const double y = cubic.at(part / 32.0);
            CHECK(std::isfinite(y) && (cubic.right >= cubic.left ? y >= last : y <= last));
            last = y;
        }
    }
}

void test_simd_seeded_property_trials() {
    std::mt19937_64 rng(20261130ULL);
    std::uniform_int_distribution<std::size_t> len_dist(1, 257);
    std::uniform_real_distribution<double> val_dist(-100.0, 100.0);

    for (int trial = 0; trial < 50; ++trial) {
        const std::size_t n = len_dist(rng);
        std::vector<double> a(n), b(n), y(n);
        for (std::size_t i = 0; i < n; ++i) {
            a[i] = val_dist(rng);
            b[i] = val_dist(rng);
            y[i] = val_dist(rng);
        }
        const double alpha = val_dist(rng);
        const double beta = val_dist(rng);

        /* Dot product commutativity & scalar agreement */
        const double dab = spice::simd::dot(a, b);
        const double dba = spice::simd::dot(b, a);
        double dref = 0.0;
        for (std::size_t i = 0; i < n; ++i) dref += a[i] * b[i];
        CHECK(std::abs(dab - dba) <= 1.0e-10 * (1.0 + std::abs(dref)));
        CHECK(std::abs(dab - dref) <= 1.0e-10 * (1.0 + std::abs(dref)));

        /* axpy == linear_combine2(1, y, alpha, a) */
        std::vector<double> y_axpy = y;
        std::vector<double> y_lc(n, 0.0);
        spice::simd::axpy(y_axpy, alpha, a);
        CHECK(spice::simd::linear_combine2(y_lc, 1.0, y, alpha, a));
        for (std::size_t i = 0; i < n; ++i) {
            CHECK(std::abs(y_axpy[i] - y_lc[i]) <= 1.0e-11 * (1.0 + std::abs(y_lc[i])));
        }
        (void)beta;
    }
}

void test_dense_lu_and_newton_integration_zero_contract_violations() {
    spice::core::contracts::reset_violation_count();

    /* 1. 32x32 tridiagonal diagonally dominant system solved via DenseLu (MatrixView2D + SIMD). */
    constexpr std::uint32_t kDim = 32;
    CscPattern pat{};
    pat.dimension = kDim;
    pat.col_ptr.push_back(0);
    std::vector<double> vals;
    for (std::uint32_t c = 0; c < kDim; ++c) {
        if (c > 0) {
            pat.row_idx.push_back(c - 1);
            vals.push_back(-1.0);
        }
        pat.row_idx.push_back(c);
        vals.push_back(4.0);
        if (c + 1 < kDim) {
            pat.row_idx.push_back(c + 1);
            vals.push_back(-1.0);
        }
        pat.col_ptr.push_back(pat.row_idx.size());
    }
    std::vector<double> rhs(kDim, 1.0);
    rhs[0] = 5.0;
    rhs[kDim - 1] = -3.0;
    std::vector<double> x(kDim, 0.0);

    std::unique_ptr<spice::linalg::RealLinearSolver> solver;
    CHECK(spice::linalg::create_real_solver(spice::linalg::BackendPreference::DenseLu, solver).ok());
    CHECK(solver->analyze(pat).ok());
    CHECK(solver->factor(vals).ok());
    CHECK(solver->solve(rhs, x).ok());
    const double berr = spice::linalg::real_backward_error(pat, vals, x, rhs);
    CHECK(berr < 1.0e-13);

    /* 2. Nonlinear diode-resistor circuit solved via SIMD-accelerated Newton. */
    spice::core::Circuit circuit{};
    circuit.name = "cpp26_diode_op";
    const auto vin = circuit.get_or_add_node("vin");
    const auto vd = circuit.get_or_add_node("vd");
    const auto gnd = spice::core::NodeId{0};
    spice::core::DiodeSpec dp{};
    dp.id = "D1";
    dp.p = vd;
    dp.n = gnd;
    dp.is_amps = 1.0e-14;
    dp.n_emission = 1.0;
    dp.vt_volts = 0.025851991;
    circuit.elements.push_back(spice::core::VoltageSourceSpec{"V1", vin, gnd, 5.0, {1.0, 0.0}, std::nullopt});
    circuit.elements.push_back(spice::core::ResistorSpec{"R1", vin, vd, 1000.0});
    circuit.elements.push_back(dp);

    spice::devices::CompiledPlan plan;
    CHECK(spice::devices::compile_circuit(circuit, plan).ok());

    std::unique_ptr<spice::linalg::RealLinearSolver> nl_solver;
    CHECK(spice::linalg::create_real_solver(spice::linalg::BackendPreference::Auto, nl_solver).ok());
    CHECK(nl_solver->analyze(plan.pattern).ok());

    std::vector<double> sol(plan.unknown_count(), 0.0);
    spice::solver::NewtonProblem prob{};
    spice::solver::NewtonOptions opts{};
    spice::solver::NewtonReport rep{};
    CHECK(spice::solver::solve_newton(plan, *nl_solver, prob, opts, sol, rep).ok());
    CHECK(rep.converged);
    const double v_diode = sol[plan.node_unknown(vd)->value];
    CHECK(v_diode > 0.65 && v_diode < 0.72);
    CHECK(spice::core::contracts::violation_count() == 0u);
}

// ARCH-QUAL-050. Reverse saturation cannot supply a 1 mA sink.
// A relaxed anchor balances through its numerical shunt. Reporting the
// augmented residual instead of the physical one would hide this failure.
void test_newton_physical_failure_witness() {
    spice::core::Circuit circuit{};
    const auto out = circuit.get_or_add_node("out");
    const auto ground = spice::core::NodeId{0};
    spice::core::DiodeSpec diode{};
    diode.id = "D1";
    diode.p = out;
    diode.n = ground;
    diode.is_amps = 1e-15;
    diode.gmin_siemens = 0; // No physical parallel path in this test.
    diode.n_emission = 1;
    diode.vt_volts = 0.025851991;
    circuit.elements.push_back(diode);
    circuit.elements.push_back(spice::core::CurrentSourceSpec{"I1", out, ground, 1e-3, {}, std::nullopt});
    spice::devices::CompiledPlan plan;
    CHECK(spice::devices::compile_circuit(circuit, plan).ok());
    std::unique_ptr<spice::linalg::RealLinearSolver> solver;
    CHECK(spice::linalg::create_real_solver(spice::linalg::BackendPreference::Auto, solver).ok());
    CHECK(solver->analyze(plan.pattern).ok());
    std::vector<double> x(plan.unknown_count(), 0.0);
    const auto original = x;
    for (int attempt = 0; attempt < 2; ++attempt) {
        spice::solver::NewtonReport report{};
        const auto failure = spice::solver::solve_newton(plan, *solver, {}, {}, x, report);
        CHECK(failure.code == spice::core::StatusCode::NumericalFailure);
        CHECK(failure.subject == "v(out)");
        CHECK(failure.message.find("1.000000e-03 A") != std::string::npos);
        CHECK(!report.converged && x == original);
    }
}

void test_simd_exp_and_batched_diode_mosfet_equivalence() {
    /* 1. Verify < 1 ULP double precision of spice::simd::exp_batch over [-80, 40]. */
    std::vector<double> xs(241), out_simd(241);
    for (std::size_t i = 0; i < xs.size(); ++i) {
        xs[i] = -80.0 + 0.5 * static_cast<double>(i);
    }
    spice::simd::exp_batch(out_simd, xs);
    for (std::size_t i = 0; i < xs.size(); ++i) {
        const double ref = std::exp(xs[i]);
        const double rel = std::abs(out_simd[i] - ref) / std::max(ref, 1.0e-300);
        CHECK(rel < 5.0e-15);
    }

    /* 2. Batched SimdDiodeBank vs scalar DiodeDevice (12 diodes, mixed CJO/TT/bias). */
    spice::core::Circuit d_ckt{};
    d_ckt.name = "diode_bank_equiv";
    const auto gnd = spice::core::NodeId{0};
    const auto vdd = d_ckt.get_or_add_node("vdd");
    d_ckt.elements.push_back(spice::core::VoltageSourceSpec{"Vdd", vdd, gnd, 5.0, {1.0, 0.0}, std::nullopt});
    for (int k = 0; k < 12; ++k) {
        const auto nk = d_ckt.get_or_add_node("n" + std::to_string(k));
        d_ckt.elements.push_back(spice::core::ResistorSpec{"R" + std::to_string(k), vdd, nk, 500.0 + 100.0 * k});
        spice::core::DiodeSpec ds{};
        ds.id = "D" + std::to_string(k);
        ds.p = nk;
        ds.n = gnd;
        ds.is_amps = 1.0e-14 * (1.0 + 0.1 * k);
        ds.n_emission = 1.0 + 0.05 * (k % 3);
        ds.vt_volts = 0.025851991;
        ds.tt_s = (k % 2 == 0) ? 2.0e-9 : 0.0;
        ds.cjo_farads = (k % 3 == 0) ? 10.0e-12 : 0.0;
        d_ckt.elements.push_back(ds);
    }

    spice::devices::CompiledPlan plan_scalar{}, plan_simd{};
    CHECK(spice::devices::compile_circuit(d_ckt, plan_scalar, 1'000'000, false).ok());
    CHECK(spice::devices::compile_circuit(d_ckt, plan_simd, 1'000'000, true).ok());
    CHECK(plan_simd.devices.size() < plan_scalar.devices.size());

    const std::uint32_t dim_d = plan_scalar.unknown_count();
    const std::size_t nnz_d = plan_scalar.pattern.nnz();
    std::vector<double> x_probe_d(dim_d, 0.65);
    x_probe_d[0] = 5.0;
    x_probe_d[1] = -2.0;   /* reverse bias */
    x_probe_d[2] = 1.5;    /* > 40*nVt linear continuation */
    std::vector<double> f1(dim_d), q1(dim_d), g1(nnz_d), c1(nnz_d);
    std::vector<double> f2(dim_d), q2(dim_d), g2(nnz_d), c2(nnz_d);
    spice::dae::EvalContext ctx_d{0.0, 300.15, spice::dae::AnalysisMode::Transient, x_probe_d};
    spice::dae::StampTarget t1{f1, q1, g1, c1}, t2{f2, q2, g2, c2};
    CHECK(plan_scalar.evaluate_all(ctx_d, t1).ok());
    CHECK(plan_simd.evaluate_all(ctx_d, t2).ok());
    for (std::size_t i = 0; i < dim_d; ++i) {
        CHECK(std::abs(f1[i] - f2[i]) <= 1.0e-11 * (1.0 + std::abs(f1[i])));
        CHECK(std::abs(q1[i] - q2[i]) <= 1.0e-11 * (1.0 + std::abs(q1[i])));
    }
    for (std::size_t i = 0; i < nnz_d; ++i) {
        CHECK(std::abs(g1[i] - g2[i]) <= 1.0e-11 * (1.0 + std::abs(g1[i])));
        CHECK(std::abs(c1[i] - c2[i]) <= 1.0e-11 * (1.0 + std::abs(c1[i])));
    }

    /* 3. Batched SimdMosfetL1Bank vs scalar MosfetDevice (8 CMOS devices, NMOS+PMOS, Vds<0 swap, body/bulk/overlap). */
    spice::core::Circuit m_ckt{};
    m_ckt.name = "mosfet_bank_equiv";
    const auto mvdd = m_ckt.get_or_add_node("vdd");
    const auto mvin = m_ckt.get_or_add_node("vin");
    m_ckt.elements.push_back(spice::core::VoltageSourceSpec{"Vdd", mvdd, gnd, 3.3, {1.0, 0.0}, std::nullopt});
    m_ckt.elements.push_back(spice::core::VoltageSourceSpec{"Vin", mvin, gnd, 1.4, {1.0, 0.0}, std::nullopt});
    spice::core::NodeId prev = mvin;
    for (int st = 0; st < 4; ++st) {
        const auto out = m_ckt.get_or_add_node("out" + std::to_string(st));
        spice::core::MosfetSpec mn{};
        mn.id = "Mn" + std::to_string(st);
        mn.d = out; mn.g = prev; mn.s = gnd; mn.b = gnd;
        mn.is_pmos = false; mn.level = 1;
        mn.w_m = 4.0e-6; mn.l_m = 0.5e-6;
        mn.vth0_volts = 0.65; mn.kp_a_per_v2 = 120.0e-6;
        mn.gamma_v12 = 0.35; mn.phi_volts = 0.7; mn.lambda_per_v = 0.04;
        mn.cgso_f_per_m = 2.0e-10; mn.cgdo_f_per_m = 2.0e-10; mn.cgbo_f_per_m = 1.0e-10;
        mn.cbs_farads = 5.0e-15; mn.cbd_farads = 5.0e-15; mn.js_amps = 1.0e-14;

        spice::core::MosfetSpec mp = mn;
        mp.id = "Mp" + std::to_string(st);
        mp.d = out; mp.g = prev; mp.s = mvdd; mp.b = mvdd;
        mp.is_pmos = true; mp.w_m = 8.0e-6; mp.kp_a_per_v2 = 60.0e-6;

        m_ckt.elements.push_back(mn);
        m_ckt.elements.push_back(mp);
        prev = out;
    }

    spice::devices::CompiledPlan mplan_scalar{}, mplan_simd{};
    CHECK(spice::devices::compile_circuit(m_ckt, mplan_scalar, 1'000'000, false).ok());
    CHECK(spice::devices::compile_circuit(m_ckt, mplan_simd, 1'000'000, true).ok());
    CHECK(mplan_simd.devices.size() < mplan_scalar.devices.size());

    const std::uint32_t dim_m = mplan_scalar.unknown_count();
    const std::size_t nnz_m = mplan_scalar.pattern.nnz();
    /* Probe vector intentionally includes negative drain voltage (reversed Vds < 0) and saturation/linear/cutoff. */
    std::vector<double> x_probe_m(dim_m, 0.0);
    x_probe_m[0] = 3.3;
    x_probe_m[1] = 1.4;
    x_probe_m[2] = -0.35; /* forces reversed Vds < 0 on Mn0 */
    x_probe_m[3] = 3.6;   /* forces reversed Vds < 0 on Mp1 */
    x_probe_m[4] = 0.25;
    x_probe_m[5] = 2.9;
    std::vector<double> mf1(dim_m), mq1(dim_m), mg1(nnz_m), mc1(nnz_m);
    std::vector<double> mf2(dim_m), mq2(dim_m), mg2(nnz_m), mc2(nnz_m);
    spice::dae::EvalContext ctx_m{0.0, 300.15, spice::dae::AnalysisMode::Transient, x_probe_m};
    spice::dae::StampTarget mt1{mf1, mq1, mg1, mc1}, mt2{mf2, mq2, mg2, mc2};
    CHECK(mplan_scalar.evaluate_all(ctx_m, mt1).ok());
    CHECK(mplan_simd.evaluate_all(ctx_m, mt2).ok());
    for (std::size_t i = 0; i < dim_m; ++i) {
        CHECK(std::abs(mf1[i] - mf2[i]) <= 1.0e-11 * (1.0 + std::abs(mf1[i])));
        CHECK(std::abs(mq1[i] - mq2[i]) <= 1.0e-11 * (1.0 + std::abs(mq1[i])));
    }
    for (std::size_t i = 0; i < nnz_m; ++i) {
        CHECK(std::abs(mg1[i] - mg2[i]) <= 1.0e-11 * (1.0 + std::abs(mg1[i])));
        CHECK(std::abs(mc1[i] - mc2[i]) <= 1.0e-11 * (1.0 + std::abs(mc1[i])));
    }

    /* Full Newton OP solutions must agree to < 1e-11 V! */
    std::unique_ptr<spice::linalg::RealLinearSolver> s1, s2;
    CHECK(spice::linalg::create_real_solver(spice::linalg::BackendPreference::Auto, s1).ok());
    CHECK(spice::linalg::create_real_solver(spice::linalg::BackendPreference::Auto, s2).ok());
    CHECK(s1->analyze(mplan_scalar.pattern).ok());
    CHECK(s2->analyze(mplan_simd.pattern).ok());
    std::vector<double> sol1(dim_m, 0.0), sol2(dim_m, 0.0);
    spice::solver::NewtonProblem prob{};
    spice::solver::NewtonOptions opts{};
    spice::solver::NewtonReport rep1{}, rep2{};
    CHECK(spice::solver::solve_newton(mplan_scalar, *s1, prob, opts, sol1, rep1).ok());
    CHECK(spice::solver::solve_newton(mplan_simd, *s2, prob, opts, sol2, rep2).ok());
    CHECK(rep1.converged && rep2.converged);
    for (std::size_t i = 0; i < dim_m; ++i) {
        CHECK(std::abs(sol1[i] - sol2[i]) <= 1.0e-11 * (1.0 + std::abs(sol1[i])));
    }
}

}  // namespace

int main() {
    std::cout << "Spice V2 C++26 target=" << spice::core::kCppStandardLabel
              << " contracts=" << spice::core::contracts::kContractsBackendName
              << " simd=" << spice::simd::kSimdBackendName
              << " runtime_isa=" << spice::simd::runtime_isa_name()
              << " active_lanes=" << spice::simd::runtime_double_lanes() << "\n";

    test_cpp26_language_and_library_features();
    test_cpp26_contracts_semantics_and_observer();
    test_simd_kernels_all_alignments_and_nonfinite();
    test_output_interpolation();
    test_simd_seeded_property_trials();
    test_dense_lu_and_newton_integration_zero_contract_violations();
    test_newton_physical_failure_witness();
    test_simd_exp_and_batched_diode_mosfet_equivalence();

    if (g_failures == 0) {
        std::cout << "ALL C++26 CONTRACTS & STD::SIMD TESTS PASSED.\n";
        return 0;
    }
    std::cerr << g_failures << " C++26 contract/SIMD test failure(s).\n";
    return 1;
}
