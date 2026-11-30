#include "analysis/analyses.hpp"
#include "analysis/m2c_analyses.hpp"
#include "core/circuit.hpp"
#include "devices/linear_devices.hpp"
#include "parser/spice_parser.hpp"

#include <cmath>
#include <complex>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#if defined(SPICE_V2_USE_CATCH2)
#  include <catch2/catch_test_macros.hpp>
#else
namespace {
int g_failed_checks = 0;
std::vector<std::pair<std::string, void (*)()>>& test_registry() {
    static std::vector<std::pair<std::string, void (*)()>> tests;
    return tests;
}
struct TestRegistrar {
    TestRegistrar(const char* name, void (*fn)()) { test_registry().emplace_back(name, fn); }
};
}  // namespace

#  define SPICE_CAT_IMPL(a, b) a##b
#  define SPICE_CAT(a, b) SPICE_CAT_IMPL(a, b)
#  define TEST_CASE(name)                                                               \
      static void SPICE_CAT(spice_m2f_fn_, __LINE__)();                                 \
      static const TestRegistrar SPICE_CAT(spice_m2f_reg_, __LINE__)(                   \
          name, &SPICE_CAT(spice_m2f_fn_, __LINE__));                                   \
      static void SPICE_CAT(spice_m2f_fn_, __LINE__)()
#  define REQUIRE(expr)                                                                 \
      do {                                                                              \
          if (!(expr)) {                                                                \
              std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " REQUIRE("        \
                        << #expr << ")\n";                                              \
              ++g_failed_checks;                                                        \
              return;                                                                   \
          }                                                                             \
      } while (false)
#endif

namespace {

using namespace spice;

std::size_t find_signal(const devices::CompiledPlan& plan, const std::string& id) {
    for (std::size_t i = 0; i < plan.signals.size(); ++i) {
        if (plan.signals[i].id == id) return i;
    }
    return plan.signals.size();
}

int run_shell_cmd(const std::string& cmd) {
#ifdef _WIN32
    return std::system(("\"" + cmd + "\"").c_str());
#else
    return std::system(cmd.c_str());
#endif
}

/* Verify analytical dF/dx and dQ/dx match central finite differences at operating state x0. */
void verify_plan_jacobian_fd(
    const devices::CompiledPlan& plan,
    const std::vector<double>& x0,
    double temp_k = 300.15,
    double eps = 1.0e-6,
    double tol = 1.0e-3) {
    const std::size_t n = plan.unknown_count();
    const std::size_t nnz = plan.pattern.nnz();
    std::vector<double> f0(n, 0.0), q0(n, 0.0), df0(nnz, 0.0), dq0(nnz, 0.0);
    dae::EvalContext ctx0{};
    ctx0.temperature_k = temp_k;
    ctx0.mode = dae::AnalysisMode::Transient;
    ctx0.x = x0;
    dae::StampTarget t0{f0, q0, df0, dq0};
    REQUIRE(plan.evaluate_all(ctx0, t0).ok());

    /* Reconstruct dense analytical Jacobians from CSC pattern. */
    std::vector<std::vector<double>> j_f(n, std::vector<double>(n, 0.0));
    std::vector<std::vector<double>> j_q(n, std::vector<double>(n, 0.0));
    for (std::size_t col = 0; col < n; ++col) {
        for (std::size_t k = plan.pattern.col_ptr[col]; k < plan.pattern.col_ptr[col + 1u]; ++k) {
            const std::size_t row = plan.pattern.row_idx[k];
            j_f[row][col] = df0[k];
            j_q[row][col] = dq0[k];
        }
    }

    for (std::size_t col = 0; col < n; ++col) {
        std::vector<double> xp = x0;
        std::vector<double> xm = x0;
        xp[col] += eps;
        xm[col] -= eps;

        std::vector<double> fp(n, 0.0), qp(n, 0.0), dfp(nnz, 0.0), dqp(nnz, 0.0);
        std::vector<double> fm(n, 0.0), qm(n, 0.0), dfm(nnz, 0.0), dqm(nnz, 0.0);
        dae::EvalContext ctxp = ctx0;
        ctxp.x = xp;
        dae::EvalContext ctxm = ctx0;
        ctxm.x = xm;
        dae::StampTarget tp{fp, qp, dfp, dqp};
        dae::StampTarget tm{fm, qm, dfm, dqm};
        REQUIRE(plan.evaluate_all(ctxp, tp).ok());
        REQUIRE(plan.evaluate_all(ctxm, tm).ok());

        for (std::size_t row = 0; row < n; ++row) {
            const double fd_f = (fp[row] - fm[row]) / (2.0 * eps);
            const double fd_q = (qp[row] - qm[row]) / (2.0 * eps);
            const double scale_f = std::max(1.0, std::max(std::abs(fd_f), std::abs(j_f[row][col])));
            const double scale_q = std::max(1.0, std::max(std::abs(fd_q), std::abs(j_q[row][col])));
            REQUIRE(std::abs(j_f[row][col] - fd_f) <= tol * scale_f);
            REQUIRE(std::abs(j_q[row][col] - fd_q) <= tol * scale_q);
        }
    }
}

}  // namespace

TEST_CASE("MOSFET LEVEL=2 (Grove-Frohman) and LEVEL=3 (Empirical Short-Channel) physics & exact Jacobians") {
    const std::string deck_l1 = R"(MOS L1
.MODEL M1 NMOS(LEVEL=1 VTO=0.8 KP=200u GAMMA=0.6 PHI=0.7 LAMBDA=0.02 TOX=20n)
VDD vdd 0 DC 5
VG g 0 DC 3
Rload vdd d 1k
M1 d g 0 0 M1 W=20u L=2u
.OP
.END
)";
    const std::string deck_l2 = R"(MOS L2
.MODEL M2 NMOS(LEVEL=2 VTO=0.8 KP=200u GAMMA=0.6 PHI=0.7 LAMBDA=0.02 TOX=20n RD=5 RS=2)
VDD vdd 0 DC 5
VG g 0 DC 3
Rload vdd d 1k
M1 d g 0 0 M2 W=20u L=2u
.OP
.END
)";
    const std::string deck_l3 = R"(MOS L3
.MODEL M3 NMOS(LEVEL=3 VTO=0.8 KP=200u GAMMA=0.5 PHI=0.7 TOX=20n THETA=0.12 VMAX=1.5e5 KAPPA=0.2 ETA=0.05 LD=0.1u RD=5 RS=2 NSUB=1e16 XJ=0.2u)
VDD vdd 0 DC 5
VG g 0 DC 3
Rload vdd d 1k
M1 d g 0 0 M3 W=20u L=2u
.OP
.END
)";

    parser::ParsedDeck p1, p2, p3;
    REQUIRE(parser::parse_spice_deck(deck_l1, p1).ok());
    REQUIRE(parser::parse_spice_deck(deck_l2, p2).ok());
    REQUIRE(parser::parse_spice_deck(deck_l3, p3).ok());

    devices::CompiledPlan pl1, pl2, pl3;
    REQUIRE(devices::compile_circuit(p1.circuit, pl1).ok());
    REQUIRE(devices::compile_circuit(p2.circuit, pl2).ok());
    REQUIRE(devices::compile_circuit(p3.circuit, pl3).ok());

    analysis::OpResult r1, r2, r3;
    REQUIRE(analysis::run_op(pl1, {}, r1).ok());
    REQUIRE(analysis::run_op(pl2, {}, r2).ok());
    REQUIRE(analysis::run_op(pl3, {}, r3).ok());

    const double id1 = -r1.values[find_signal(pl1, "i(VDD)")];
    const double id2 = -r2.values[find_signal(pl2, "i(VDD)")];
    const double id3 = -r3.values[find_signal(pl3, "i(VDD)")];

    REQUIRE(id1 > 1.0e-3);
    REQUIRE(id2 > 0.5e-3);
    REQUIRE(id2 < id1);
    REQUIRE(id3 > 0.3e-3);
    REQUIRE(id3 < id1);

    /* Exact analytical Jacobian check on Level 2 and Level 3 (including RD/RS internal nodes). */
    verify_plan_jacobian_fd(pl2, r2.values, 300.15, 1.0e-6, 1.0e-3);
    verify_plan_jacobian_fd(pl3, r3.values, 300.15, 1.0e-6, 1.0e-3);
}

TEST_CASE("Native Power IGBT (NIGBT/PIGBT) knee voltage, conductivity modulation, carrier tail, and exact Jacobian") {
    /* 1. Verify collector-emitter offset knee (Vce < Vce_knee blocks; Vce > Vce_knee conducts). */
    const std::string knee_deck = R"(IGBT Knee
.MODEL IG1 NIGBT(VT=4.0 KP=5.0 THETA=0.05 LAMBDA=0.01 VCE_KNEE=0.85 RC_ON=0.05 BETA_PNP=0.8 TAU=200n CGS=1n CGD=100p CCE=200p)
VG g 0 DC 10
VC c 0 DC 0.3
Z1 c g 0 IG1
.OP
.END
)";
    parser::ParsedDeck pk;
    REQUIRE(parser::parse_spice_deck(knee_deck, pk).ok());
    devices::CompiledPlan plk;
    REQUIRE(devices::compile_circuit(pk.circuit, plk).ok());
    analysis::OpResult rk;
    REQUIRE(analysis::run_op(plk, {}, rk).ok());
    const double ic_below_knee = -rk.values[find_signal(plk, "i(VC)")];
    REQUIRE(ic_below_knee < 0.05);

    /* 2. Active conduction & exact analytical Jacobian check (including internal qtail state node). */
    const std::string active_deck = R"(IGBT Active
.MODEL IG1 NIGBT(VT=4.0 KP=4.0 THETA=0.05 LAMBDA=0.01 VCE_KNEE=0.85 RC_ON=0.05 BETA_PNP=0.8 TAU=200n CGS=1n CGD=100p CCE=200p BV=600)
VBUS bus 0 DC 100
RL bus c 10
VG g 0 DC 8
Z1 c g 0 IG1
.OP
.END
)";
    parser::ParsedDeck pa;
    REQUIRE(parser::parse_spice_deck(active_deck, pa).ok());
    devices::CompiledPlan pla;
    REQUIRE(devices::compile_circuit(pa.circuit, pla).ok());
    analysis::OpResult ra;
    REQUIRE(analysis::run_op(pla, {}, ra).ok());
    const double vc_on = ra.values[find_signal(pla, "v(c)")];
    const double ic_on = -ra.values[find_signal(pla, "i(VBUS)")];
    REQUIRE(vc_on > 0.8);
    REQUIRE(vc_on < 5.0);
    REQUIRE(ic_on > 9.0);
    verify_plan_jacobian_fd(pla, ra.values, 300.15, 1.0e-6, 1.0e-3);
    for (auto pref : {linalg::BackendPreference::SparseLu, linalg::BackendPreference::DenseLu}) {
        analysis::AnalysisCommonOptions alt_opt{};
        alt_opt.backend = pref;
        analysis::OpResult ra_alt;
        REQUIRE(analysis::run_op(pla, alt_opt, ra_alt).ok());
        REQUIRE(std::abs(ra_alt.values[find_signal(pla, "v(c)")] - vc_on) < 1.0e-9);
    }

    /* 3. Transient turn-off tail current verification: TAU=500n produces lingering tail decay. */
    const std::string tran_tail = R"(IGBT Tail
.MODEL IG_TAIL NIGBT(VT=4.0 KP=4.0 THETA=0.05 LAMBDA=0.01 VCE_KNEE=0.85 RC_ON=0.05 BETA_PNP=1.2 TAU=500n CGS=100p CGD=10p CCE=20p)
VBUS bus 0 DC 100
RL bus c 10
VG g 0 PULSE(10 0 1u 20n 20n 5u 20u)
Z1 c g 0 IG_TAIL
.TRAN 20n 3u
.END
)";
    parser::ParsedDeck pt;
    REQUIRE(parser::parse_spice_deck(tran_tail, pt).ok());
    devices::CompiledPlan plt;
    REQUIRE(devices::compile_circuit(pt.circuit, plt).ok());
    analysis::TransientOptions topts{};
    topts.step_s = 20.0e-9;
    topts.stop_s = 3.0e-6;
    topts.max_step_s = 50.0e-9;
    analysis::TransientResult rt;
    REQUIRE(analysis::run_transient(plt, topts, rt).ok());
    const std::size_t idx_c = find_signal(plt, "v(c)");
    double vc_at_tail = 100.0;
    double vc_at_end = 0.0;
    for (const auto& s : rt.samples) {
        if (std::abs(s.time_s - 1.35e-6) < 40.0e-9) vc_at_tail = s.values[idx_c];
        vc_at_end = s.values[idx_c];
    }
    REQUIRE(vc_at_tail < 85.0);
    REQUIRE(vc_at_end > 96.0);
}

TEST_CASE("Enhanced JFET with RD/RS, VTOTC/BETATCE temperature scaling, noise, and exact Jacobian") {
    const std::string deck = R"(JFET Enhanced
.MODEL J2N5457 NJF(VTO=-1.8 BETA=1.125m LAMBDA=2.3m RD=50 RS=50 N=1.05 FC=0.5 CGS=4.6p CGD=4.0p PB=1.0 VTOTC=-2.5m BETATCE=-0.5 KF=1e-18 AF=1.0)
VDD vdd 0 DC 12
RD vdd d 1k
RS s 0 200
RG g 0 1Meg
J1 d g s J2N5457
.OP
.NOISE V(d) VDD DEC 5 100 100k
.END
)";
    parser::ParsedDeck p;
    REQUIRE(parser::parse_spice_deck(deck, p).ok());
    devices::CompiledPlan pl;
    REQUIRE(devices::compile_circuit(p.circuit, pl).ok());

    analysis::OpResult op_27, op_85;
    analysis::AnalysisCommonOptions c27{};
    c27.temperature_k = 300.15;
    analysis::AnalysisCommonOptions c85{};
    c85.temperature_k = 358.15;
    REQUIRE(analysis::run_op(pl, c27, op_27).ok());
    REQUIRE(analysis::run_op(pl, c85, op_85).ok());

    const double id_27 = -op_27.values[find_signal(pl, "i(VDD)")];
    const double id_85 = -op_85.values[find_signal(pl, "i(VDD)")];
    REQUIRE(id_27 > 1.0e-3);
    REQUIRE(std::abs(id_85 - id_27) > 1.0e-5);

    verify_plan_jacobian_fd(pl, op_27.values, 300.15, 1.0e-6, 1.0e-3);

    analysis::NoiseOptions nopt{};
    nopt.out_p = p.circuit.get_or_add_node("d");
    nopt.out_n = core::NodeId{0};
    nopt.input_source_id = "VDD";
    nopt.frequencies_hz = {10.0, 1.0e5};
    analysis::NoiseResult nres;
    REQUIRE(analysis::run_noise(pl, nopt, nres).ok());
    REQUIRE(nres.points.size() == 2u);
    REQUIRE(nres.points[0].onoise_v_per_sqrt_hz > nres.points[1].onoise_v_per_sqrt_hz);
    REQUIRE(nres.points[1].onoise_v_per_sqrt_hz > 1.0e-9);
}

TEST_CASE("Behavioral nonlinear inductor Flux={expr} and L={expr} in AC") {
    const std::string flux_deck = R"(Flux Inductor
V1 in 0 DC 0 AC 1
R1 in mid 100
L1 mid 0 Flux={10m*x}
.OP
.END
)";
    parser::ParsedDeck pf;
    REQUIRE(parser::parse_spice_deck(flux_deck, pf).ok());
    devices::CompiledPlan plf;
    REQUIRE(devices::compile_circuit(pf.circuit, plf).ok());
    analysis::AcOptions aco{};
    aco.frequencies_hz = {10000.0 / (2.0 * std::numbers::pi)};
    analysis::AcResult acr;
    REQUIRE(analysis::run_ac(plf, aco, acr).ok());
    const std::complex<double> vmid = acr.points[0].values[find_signal(plf, "v(mid)")];
    REQUIRE(std::abs(vmid.real() - 0.5) < 1.0e-6);
    REQUIRE(std::abs(vmid.imag() - 0.5) < 1.0e-6);

    /* Saturating flux Phi(x) = 1m * tanh(x) at DC bias I = 1 A -> L_inc = 1m * sech^2(1). */
    const std::string sat_deck = R"(Sat Flux
I1 0 mid DC 1 AC 1
R1 mid 0 1k
L1 mid 0 Flux={1m*tanh(x)}
.OP
.END
)";
    parser::ParsedDeck ps;
    REQUIRE(parser::parse_spice_deck(sat_deck, ps).ok());
    devices::CompiledPlan pls;
    REQUIRE(devices::compile_circuit(ps.circuit, pls).ok());
    analysis::AcOptions aco2{};
    aco2.frequencies_hz = {1000.0};
    analysis::AcResult acr2;
    REQUIRE(analysis::run_ac(pls, aco2, acr2).ok());
    const double l_inc_expected = 1.0e-3 / (std::cosh(1.0) * std::cosh(1.0));
    const double omega = 2.0 * std::numbers::pi * 1000.0;
    const std::complex<double> z_exp = 1.0 / (1.0 / 1000.0 + 1.0 / std::complex<double>{0.0, omega * l_inc_expected});
    const std::complex<double> v_sat = acr2.points[0].values[find_signal(pls, "v(mid)")];
    REQUIRE(std::abs(v_sat - z_exp) < 1.0e-6);

    /* Behavioral L={expr} incremental inductance form. */
    const std::string lind_deck = R"(Beh L
V1 in 0 DC 0 AC 1
R1 in mid 100
L1 mid 0 L={10m/(1 + 0.1*x*x)}
.OP
.END
)";
    parser::ParsedDeck pl_dec;
    REQUIRE(parser::parse_spice_deck(lind_deck, pl_dec).ok());
    devices::CompiledPlan pll;
    REQUIRE(devices::compile_circuit(pl_dec.circuit, pll).ok());
    analysis::AcResult acr3;
    REQUIRE(analysis::run_ac(pll, aco, acr3).ok());
    const std::complex<double> vmid3 = acr3.points[0].values[find_signal(pll, "v(mid)")];
    REQUIRE(std::abs(vmid3.real() - 0.5) < 1.0e-6);
    REQUIRE(std::abs(vmid3.imag() - 0.5) < 1.0e-6);
}

TEST_CASE("Frequency-domain LAPLACE and FREQ behavioral sources (E and G) match exact complex H(jw)") {
    const std::string lap_deck = R"(Laplace Test
.PARAM FC=1k
V1 in 0 DC 2 AC 1
E1 out 0 LAPLACE {V(in)} = {1 / (1 + sqrt(2)*(s/(2*pi*FC)) + (s/(2*pi*FC))^2)}
Rload out 0 1k
G1 gnode 0 in 0 LAPLACE = {1e-3 / (1 + s/(2*pi*FC))}
Rg gnode 0 1k
.OP
.END
)";
    parser::ParsedDeck p;
    REQUIRE(parser::parse_spice_deck(lap_deck, p).ok());
    devices::CompiledPlan pl;
    REQUIRE(devices::compile_circuit(p.circuit, pl).ok());

    analysis::OpResult op;
    REQUIRE(analysis::run_op(pl, {}, op).ok());
    REQUIRE(std::abs(op.values[find_signal(pl, "v(out)")] - 2.0) < 1.0e-9);
    REQUIRE(std::abs(op.values[find_signal(pl, "v(gnode)")] + 2.0) < 1.0e-9);

    analysis::AcOptions aco{};
    aco.frequencies_hz = {1000.0, 10000.0};
    analysis::AcResult acr;
    REQUIRE(analysis::run_ac(pl, aco, acr).ok());
    const std::complex<double> v_out_1k = acr.points[0].values[find_signal(pl, "v(out)")];
    const std::complex<double> v_out_10k = acr.points[1].values[find_signal(pl, "v(out)")];
    const std::complex<double> v_g_1k = acr.points[0].values[find_signal(pl, "v(gnode)")];
    REQUIRE(std::abs(v_out_1k.real()) < 1.0e-9);
    REQUIRE(std::abs(v_out_1k.imag() + 1.0 / std::sqrt(2.0)) < 1.0e-9);
    REQUIRE(std::abs(std::abs(v_out_10k) - 1.0 / std::sqrt(1.0 + 10000.0)) < 1.0e-6);
    REQUIRE(std::abs(v_g_1k.real() + 0.5) < 1.0e-9);
    REQUIRE(std::abs(v_g_1k.imag() - 0.5) < 1.0e-9);

    const std::string freq_deck = R"(Freq Table Test
V1 in 0 DC 1 AC 1
E1 out 0 FREQ {V(in)} = DB (100, 0, 0) (10k, -20, -90)
R1 out 0 1k
.OP
.END
)";
    parser::ParsedDeck pf;
    REQUIRE(parser::parse_spice_deck(freq_deck, pf).ok());
    devices::CompiledPlan plf;
    REQUIRE(devices::compile_circuit(pf.circuit, plf).ok());
    analysis::AcOptions aco_f{};
    aco_f.frequencies_hz = {100.0, 1000.0, 10000.0};
    analysis::AcResult acf;
    REQUIRE(analysis::run_ac(plf, aco_f, acf).ok());
    const std::size_t io = find_signal(plf, "v(out)");
    const std::complex<double> exp_1k = std::polar(std::pow(10.0, -10.0 / 20.0), -45.0 * std::numbers::pi / 180.0);
    REQUIRE(std::abs(acf.points[0].values[io] - std::complex<double>{1.0, 0.0}) < 1.0e-9);
    REQUIRE(std::abs(acf.points[1].values[io] - exp_1k) < 1.0e-9);
    REQUIRE(std::abs(acf.points[2].values[io] - std::complex<double>{0.0, -0.1}) < 1.0e-9);
}

TEST_CASE("Uniform Distributed RC Line (URC) and Multi-Winding Mutual Coupling K1 L1 L2 L3") {
    const std::string urc_deck = R"(URC Test
.MODEL UMOD URC(RPERL=10k CPERL=1u)
V1 in 0 DC 1 AC 1
U1 in out 0 UMOD L=1m N=24
Rload out 0 100Meg
.OP
.END
)";
    parser::ParsedDeck pu;
    REQUIRE(parser::parse_spice_deck(urc_deck, pu).ok());
    devices::CompiledPlan plu;
    REQUIRE(devices::compile_circuit(pu.circuit, plu).ok());
    analysis::AcOptions aco{};
    aco.frequencies_hz = {1.0e6, 1.0e7};
    analysis::AcResult acu;
    REQUIRE(analysis::run_ac(plu, aco, acu).ok());
    const std::size_t iou = find_signal(plu, "v(out)");
    for (std::size_t i = 0; i < aco.frequencies_hz.size(); ++i) {
        const double w = 2.0 * std::numbers::pi * aco.frequencies_hz[i];
        const std::complex<double> gamma = std::sqrt(std::complex<double>{0.0, w * 10.0 * 1.0e-9});
        const std::complex<double> h_exact = 1.0 / std::cosh(gamma);
        REQUIRE(std::abs(acu.points[i].values[iou] - h_exact) < 5.0e-3);
    }

    const std::string k_deck = R"(3-Winding Transformer
V1 p 0 DC 0 AC 1
Rp p p1 1m
L1 p1 0 1m
L2 s1 0 4m
L3 s2 0 9m
R1 s1 0 100k
R2 s2 0 100k
K1 L1 L2 L3 0.999
.OP
.END
)";
    parser::ParsedDeck pk;
    REQUIRE(parser::parse_spice_deck(k_deck, pk).ok());
    devices::CompiledPlan plk;
    REQUIRE(devices::compile_circuit(pk.circuit, plk).ok());
    analysis::AcOptions acok{};
    acok.frequencies_hz = {10000.0};
    analysis::AcResult ack;
    REQUIRE(analysis::run_ac(plk, acok, ack).ok());
    const double vs1 = std::abs(ack.points[0].values[find_signal(plk, "v(s1)")]);
    const double vs2 = std::abs(ack.points[0].values[find_signal(plk, "v(s2)")]);
    REQUIRE(std::abs(vs1 - 2.0 * 0.999) < 0.01);
    REQUIRE(std::abs(vs2 - 3.0 * 0.999) < 0.01);
}

TEST_CASE(".ALTER multi-scenario execution, deck directives, and fail-closed validation") {
    namespace fs = std::filesystem;
    const std::string suffix = std::to_string(std::hash<std::string>{}(SPICE_V2_CLI_PATH)) + "_m2f";
    const fs::path tmp_dir = fs::temp_directory_path() / ("spice_v2_m2f_" + suffix);
    fs::create_directories(tmp_dir);

    const fs::path deck_path = tmp_dir / "alter_deck.cir";
    const fs::path out_json = tmp_dir / "alter_out.json";
    {
        std::ofstream ofs(deck_path);
        ofs << ".TITLE Base Divider\n"
            << ".WIDTH OUT=120\n"
            << ".PROTECT\n"
            << ".PARAM RLOAD=1k\n"
            << ".PARAM R2={RLOAD}\n"
            << ".UNPROTECT\n"
            << "V1 in 0 DC 10\n"
            << "R1 in out 1k\n"
            << "R2 out 0 {R2}\n"
            << ".OP\n"
            << ".MEAS OP VOUT FIND v(out) AT=0\n"
            << ".ALTER high_load\n"
            << ".PARAM RLOAD=3k\n"
            << ".ALTER elem_override\n"
            << ".TEMP 85\n"
            << "R1 in out 4k\n"
            << ".END\n";
    }

    const std::string cmd =
        "\"" + std::string(SPICE_V2_CLI_PATH) + "\" run \"" + deck_path.string() +
        "\" --json \"" + out_json.string() + "\"";
    REQUIRE(run_shell_cmd(cmd) == 0);

    std::ifstream ifs(out_json);
    std::ostringstream oss;
    oss << ifs.rdbuf();
    const std::string js = oss.str();
    REQUIRE(js.find("\"alter_scenarios\"") != std::string::npos);
    REQUIRE(js.find("\"title\": \"high_load\"") != std::string::npos);
    REQUIRE(js.find("\"title\": \"elem_override\"") != std::string::npos);
    REQUIRE(js.find("\"VOUT\": 5") != std::string::npos);
    REQUIRE(js.find("\"VOUT\": 7.5") != std::string::npos);
    REQUIRE(js.find("\"VOUT\": 2") != std::string::npos);
    REQUIRE(js.find("\"temperature_c\": 85") != std::string::npos);

    /* Fail-closed checks on malformed LAPLACE, non-monotonic FREQ, unknown IGBT/URC params. */
    parser::ParsedDeck bad;
    REQUIRE(!parser::parse_spice_deck("Bad IGBT\n.MODEL M1 NIGBT(FAKE=1)\nZ1 c g 0 M1\n.OP\n.END\n", bad).ok());
    REQUIRE(!parser::parse_spice_deck("Bad URC\n.MODEL U1 URC(FAKE=1)\nU1 a b 0 U1 L=1m\n.OP\n.END\n", bad).ok());
    REQUIRE(!parser::parse_spice_deck("Bad FREQ\nV1 in 0 1\nE1 out 0 FREQ {V(in)} = (1k, 0, 0) (100, -3, -45)\n.OP\n.END\n", bad).ok());

    parser::ParsedDeck bad_lap;
    REQUIRE(parser::parse_spice_deck("Bad Laplace\nV1 in 0 1\nE1 out 0 LAPLACE {V(in)} = {1 / (s + @@@)}\nR1 out 0 1k\n.OP\n.END\n", bad_lap).ok());
    devices::CompiledPlan bad_plan;
    REQUIRE(!devices::compile_circuit(bad_lap.circuit, bad_plan).ok());

    std::error_code ec;
    fs::remove_all(tmp_dir, ec);
}

#if !defined(SPICE_V2_USE_CATCH2)
int main() {
    for (const auto& [name, fn] : test_registry()) {
        std::cout << "[RUN ] " << name << "\n";
        const int before = g_failed_checks;
        fn();
        if (g_failed_checks == before) {
            std::cout << "[PASS] " << name << "\n";
        }
    }
    if (g_failed_checks != 0) {
        std::cerr << g_failed_checks << " check(s) failed.\n";
        return 1;
    }
    std::cout << "All " << test_registry().size() << " M2f models & deck compatibility tests passed.\n";
    return 0;
}
#endif
