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

}  // namespace

int main() {
    std::cout << "Spice V2 C++26 target=" << spice::core::kCppStandardLabel
              << " contracts=" << spice::core::contracts::kContractsBackendName
              << " simd=" << spice::simd::kSimdBackendName
              << " lanes=" << spice::simd::kDoubleLanes << "\n";

    test_cpp26_language_and_library_features();
    test_cpp26_contracts_semantics_and_observer();
    test_simd_kernels_all_alignments_and_nonfinite();
    test_simd_seeded_property_trials();
    test_dense_lu_and_newton_integration_zero_contract_violations();

    if (g_failures == 0) {
        std::cout << "ALL C++26 CONTRACTS & STD::SIMD TESTS PASSED.\n";
        return 0;
    }
    std::cerr << g_failures << " C++26 contract/SIMD test failure(s).\n";
    return 1;
}
