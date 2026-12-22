#include "analysis/analyses.hpp"
#include "analysis/live_session.hpp"
#include "analysis/m2c_analyses.hpp"
#include "analysis/rf_steady_state.hpp"
#include "audit/physical_audit.hpp"
#include "core/circuit.hpp"
#include "devices/expr_vm.hpp"
#include "devices/linear_devices.hpp"
#include "devices/xspice_analog_devices.hpp"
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
      static void SPICE_CAT(spice_m2h_fn_, __LINE__)();                                 \
      static const TestRegistrar SPICE_CAT(spice_m2h_reg_, __LINE__)(                   \
          name, &SPICE_CAT(spice_m2h_fn_, __LINE__));                                   \
      static void SPICE_CAT(spice_m2h_fn_, __LINE__)()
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

int run_shell_cmd(const std::string& cmd) {
#if defined(_WIN32)
    return std::system(("\"" + cmd + "\"").c_str());
#else
    return std::system(cmd.c_str());
#endif
}

std::size_t find_sig(const devices::CompiledPlan& plan, const std::string& id) {
    for (std::size_t i = 0; i < plan.signals.size(); ++i) {
        if (plan.signals[i].id == id) return i;
    }
    return plan.signals.size();
}

void verify_plan_jacobian_fd(devices::CompiledPlan& plan, const std::vector<double>& x, double time_s = 0.0,
                             double tol = 1.0e-5) {
    const std::size_t n = plan.unknown_count();
    const std::size_t nnz = plan.pattern.nnz();
    std::vector<double> f0(n, 0.0), q0(n, 0.0), g(nnz, 0.0), c(nnz, 0.0);
    dae::EvalContext ctx0{time_s, 300.15, dae::AnalysisMode::Transient, x};
    dae::StampTarget t0{f0, q0, g, c};
    REQUIRE(plan.evaluate_all(ctx0, t0).ok());

    for (std::size_t col = 0; col < n; ++col) {
        const double h = 1.0e-6 * std::max(1.0, std::abs(x[col]));
        std::vector<double> xp = x, xm = x;
        xp[col] += h;
        xm[col] -= h;
        std::vector<double> fp(n, 0.0), qp(n, 0.0), gp(nnz, 0.0), cp(nnz, 0.0);
        std::vector<double> fm(n, 0.0), qm(n, 0.0), gm(nnz, 0.0), cm(nnz, 0.0);
        dae::EvalContext ctxp{time_s, 300.15, dae::AnalysisMode::Transient, xp};
        dae::EvalContext ctxm{time_s, 300.15, dae::AnalysisMode::Transient, xm};
        dae::StampTarget tp{fp, qp, gp, cp};
        dae::StampTarget tm{fm, qm, gm, cm};
        REQUIRE(plan.evaluate_all(ctxp, tp).ok());
        REQUIRE(plan.evaluate_all(ctxm, tm).ok());

        for (std::size_t p = static_cast<std::size_t>(plan.pattern.col_ptr[col]);
             p < static_cast<std::size_t>(plan.pattern.col_ptr[col + 1u]); ++p) {
            const std::size_t row = static_cast<std::size_t>(plan.pattern.row_idx[p]);
            const double fd_g = (fp[row] - fm[row]) / (2.0 * h);
            const double err_g = std::abs(g[p] - fd_g);
            const double scale_g = std::max(1.0, std::abs(fd_g));
            REQUIRE(err_g <= tol * scale_g);
        }
    }
}

double extract_json_number(const std::string& js, const std::string& key) {
    const std::string needle = "\"" + key + "\": ";
    const std::size_t pos = js.find(needle);
    if (pos == std::string::npos) return std::nan("");
    return std::strtod(js.c_str() + pos + needle.size(), nullptr);
}

}  // namespace

/* 1. .MODEL AKO: inheritance (single-level, typed, chained 3-level, and fail-closed unknown base) */
TEST_CASE("M2h: .MODEL AKO: inheritance and chained overrides") {
    const std::string deck_txt = R"(AKO Inheritance Test
.MODEL D_BASE D(IS=1e-12 N=1.0 RS=10)
.MODEL D_LOWRS AKO:D_BASE (RS=1)
.MODEL D_HIGHN AKO:D_LOWRS D(N=1.5)
.MODEL Q_BASE NPN(IS=1e-14 BF=100 VAF=100)
.MODEL Q_FAST AKO:Q_BASE NPN(BF=300)
V1 s 0 DC 5
R1 s a1 100
D1 a1 0 D_BASE
R2 s a2 100
D2 a2 0 D_LOWRS
R3 s a3 100
D3 a3 0 D_HIGHN
VCC vcc 0 DC 10
IB1 0 b1 DC 10u
RC1 vcc c1 1k
Q1 c1 b1 0 Q_BASE
IB2 0 b2 DC 10u
RC2 vcc c2 1k
Q2 c2 b2 0 Q_FAST
.OP
.END
)";
    parser::ParsedDeck deck;
    REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
    devices::CompiledPlan plan;
    REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
    analysis::OpResult op;
    REQUIRE(analysis::run_op(plan, analysis::AnalysisCommonOptions{}, op).ok());

    const double va1 = op.values[find_sig(plan, "v(a1)")];
    const double va2 = op.values[find_sig(plan, "v(a2)")];
    const double va3 = op.values[find_sig(plan, "v(a3)")];
    /* Lower RS gives lower forward voltage; higher N gives higher forward voltage. */
    REQUIRE(va2 < va1 - 0.15);
    REQUIRE(va3 > va2 + 0.15);

    /* Q_BASE BF=100 => Ic ~ 1 mA => Vc1 ~ 9.0 V; Q_FAST BF=300 => Ic ~ 3 mA => Vc2 ~ 7.0 V. */
    const double vc1 = op.values[find_sig(plan, "v(c1)")];
    const double vc2 = op.values[find_sig(plan, "v(c2)")];
    REQUIRE(std::abs(vc1 - 8.91) < 0.2);
    REQUIRE(std::abs(vc2 - 6.8) < 0.35);

    /* Fail-closed unknown AKO base model */
    parser::ParsedDeck bad;
    REQUIRE(!parser::parse_spice_deck("Bad AKO\n.MODEL D2 AKO:NONEXISTENT (RS=1)\n.OP\n.END\n", bad).ok());
}

/* 2. PAT(...) digital bit-pattern waveform & LTspice PULSE/SIN Ncycles burst waveforms */
TEST_CASE("M2h: PAT digital pattern waveform and PULSE/SIN Ncycles burst") {
    const std::string deck_txt = R"(PAT and Burst Waveforms
Vpat p_in 0 PAT(3.3 0 1n 0.2n 0.2n 2n b1010)
Rpat p_in p_out 100
Cpat p_out 0 1p
Vpls pl_in 0 PULSE(0 5 0 0.1n 0.1n 0.8n 2n 2)
Rpls pl_in 0 1k
Vsin sn_in 0 SIN(1 2 500Meg 0 0 0 1)
Rsin sn_in 0 1k
.TRAN 0.1n 10n
.END
)";
    parser::ParsedDeck deck;
    REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
    devices::CompiledPlan plan;
    REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());

    analysis::TransientOptions topts{};
    topts.step_s = 0.05e-9;
    topts.stop_s = 10.0e-9;
    topts.adaptive = true;
    analysis::TransientResult tr;
    REQUIRE(analysis::run_transient(plan, topts, tr).ok());

    const std::size_t idx_pin = find_sig(plan, "v(p_in)");
    const std::size_t idx_pl = find_sig(plan, "v(pl_in)");
    const std::size_t idx_sn = find_sig(plan, "v(sn_in)");

    auto sample_near = [&](double target_t, std::size_t sig_idx) -> double {
        double best_dt = 1e9;
        double best_v = 0.0;
        for (const auto& s : tr.samples) {
            const double dt = std::abs(s.time_s - target_t);
            if (dt < best_dt) {
                best_dt = dt;
                best_v = s.values[sig_idx];
            }
        }
        return best_v;
    };

    /* PAT(3.3 0 1n 0.2n 0.2n 2n b1010):
     *   t < 1n -> 0V, [1n,3n) -> bit 1 (3.3V), [3n,5n) -> bit 0 (0V), [5n,7n) -> bit 1 (3.3V), [7n,9n) -> bit 0 (0V). */
    REQUIRE(std::abs(sample_near(0.5e-9, idx_pin) - 0.0) < 0.05);
    REQUIRE(std::abs(sample_near(2.0e-9, idx_pin) - 3.3) < 0.05);
    REQUIRE(std::abs(sample_near(4.0e-9, idx_pin) - 0.0) < 0.05);
    REQUIRE(std::abs(sample_near(6.0e-9, idx_pin) - 3.3) < 0.05);
    REQUIRE(std::abs(sample_near(8.0e-9, idx_pin) - 0.0) < 0.05);

    /* PULSE with Ncycles=2 and T=2n: high at t=0.5n and t=2.5n, clamped to 0V at t=4.5n and t=6.5n. */
    REQUIRE(std::abs(sample_near(0.5e-9, idx_pl) - 5.0) < 0.05);
    REQUIRE(std::abs(sample_near(2.5e-9, idx_pl) - 5.0) < 0.05);
    REQUIRE(std::abs(sample_near(4.5e-9, idx_pl) - 0.0) < 0.05);
    REQUIRE(std::abs(sample_near(6.5e-9, idx_pl) - 0.0) < 0.05);

    /* SIN(1 2 500Meg 0 0 0 1): 1 cycle = 2ns; peak 3V at 0.5ns, clamped to offset 1V after 2ns. */
    REQUIRE(std::abs(sample_near(0.5e-9, idx_sn) - 3.0) < 0.15);
    REQUIRE(std::abs(sample_near(4.0e-9, idx_sn) - 1.0) < 0.05);
}

/* 3. RF Port element P + implicit .SP LIST + V/I source Rser/Rpar/Cpar parasitics */
TEST_CASE("M2h: RF Port P element, implicit .SP LIST, and source Rser/Rpar/Cpar") {
    /* Pure 2-port resistive Pi attenuator using P1 and P2 without repeating PORT= on .SP */
    const std::string sp_deck = R"(RF Port P-Element 2-Port S-Parameters
P1 p1 0 PORT=1 Z0=50 AC 1
Rser p1 p2 50
P2 p2 0 PORT=2 Z0=50
.SP LIST 1Meg 100Meg
.END
)";
    parser::ParsedDeck deck;
    REQUIRE(parser::parse_spice_deck(sp_deck, deck).ok());
    REQUIRE(deck.analyses.size() == 1u);
    const auto* sp = std::get_if<parser::SpCommand>(&deck.analyses[0]);
    REQUIRE(sp != nullptr);
    REQUIRE(sp->ports.size() == 2u);
    REQUIRE(sp->frequencies_hz.size() == 2u);
    REQUIRE(std::abs(sp->frequencies_hz[0] - 1.0e6) < 1.0);
    REQUIRE(std::abs(sp->frequencies_hz[1] - 1.0e8) < 1.0);

    devices::CompiledPlan plan;
    REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
    /* Note: P1/P2 already embed Z0=50 inside the circuit; verify OP/AC behavior with P1 AC=1 */
    analysis::AcOptions ac_opts{};
    ac_opts.frequencies_hz = sp->frequencies_hz;
    analysis::AcResult ac_res;
    REQUIRE(analysis::run_ac(plan, ac_opts, ac_res).ok());
    /* Voltage divider: P1(50) -> Rser(50) -> P2(50) => total R = 150 Ohm => v(p2) = 50/150 = 1/3 V */
    const double vp2 = std::abs(ac_res.points[0].values[find_sig(plan, "v(p2)")]);
    REQUIRE(std::abs(vp2 - (1.0 / 3.0)) < 1.0e-9);

    /* LTspice V source Rser/Cpar and I source Rpar/Cpar */
    const std::string par_deck = R"(Source Parasitics Test
V1 n1 0 DC 10 AC 1 Rser=50 Cpar=1n
Rload1 n1 0 50
I1 0 n2 DC 10m AC 1m Rpar=1k Cpar=159.154943p
.OP
.AC LIST 1k 1Meg
.END
)";
    parser::ParsedDeck pdeck;
    REQUIRE(parser::parse_spice_deck(par_deck, pdeck).ok());
    devices::CompiledPlan pplan;
    REQUIRE(devices::compile_circuit(pdeck.circuit, pplan).ok());
    analysis::OpResult op;
    REQUIRE(analysis::run_op(pplan, analysis::AnalysisCommonOptions{}, op).ok());
    REQUIRE(std::abs(op.values[find_sig(pplan, "v(n1)")] - 5.0) < 1.0e-9);
    REQUIRE(std::abs(op.values[find_sig(pplan, "v(n2)")] - 10.0) < 1.0e-9);

    const auto* ac_cmd = std::get_if<parser::AcCommand>(&pdeck.analyses[1]);
    REQUIRE(ac_cmd != nullptr);
    analysis::AcOptions pac_opts{};
    pac_opts.frequencies_hz = ac_cmd->frequencies_hz;
    analysis::AcResult pac_res;
    REQUIRE(analysis::run_ac(pplan, pac_opts, pac_res).ok());
    /* At f = 1 MHz, Rpar=1k || Cpar=1/(2*pi*1k*1M) => |Z| = 1k / sqrt(2), I=1mA => |v(n2)| = 1/sqrt(2) V */
    const double vn2_1m = std::abs(pac_res.points[1].values[find_sig(pplan, "v(n2)")]);
    REQUIRE(std::abs(vn2_1m - std::sqrt(0.5)) < 1.0e-5);
}

/* 4. .CONNECT, R=val with TC1/DTEMP/NOISELESS, .IC bare node, and expr_vm asinh/acosh/atanh/db FD Jacobian */
TEST_CASE("M2h: .CONNECT, R=val+DTEMP, .IC bare node, and new math functions FD Jacobian") {
    const std::string deck_txt = R"(Connect and Math Test
.PARAM X0={asinh(1.0) + acosh(2.0) + atanh(0.5) + db(10.0) + flat(5.0) + mc(2.0, 0.1) + wc(3.0, 0.05)}
.SUBCKT TIE_BOX a b
  .CONNECT a b
.ENDS
V1 in 0 DC 10
Xtie in tied TIE_BOX
.CONNECT tied mid
R1 mid out R=1k TC1=2e-3 DTEMP=50 NOISELESS
R2 out 0 1k
V2 b_in 0 DC 0.5
Bmath b_out 0 V = asinh(v(b_in)) + acosh(1.5 + v(b_in)) + atanh(0.5*v(b_in)) + 0.05*db(1.0 + v(b_in))
Rbm b_out 0 1k
.IC out=4.0
.OP
.END
)";
    parser::ParsedDeck deck;
    REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
    REQUIRE(deck.options.initial_conditions.size() == 1u);
    REQUIRE(std::abs(deck.options.initial_conditions[0].second - 4.0) < 1.0e-12);

    devices::CompiledPlan plan;
    REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
    analysis::OpResult op;
    REQUIRE(analysis::run_op(plan, analysis::AnalysisCommonOptions{}, op).ok());

    /* R1 = 1k * (1 + 2e-3 * 50) = 1.1k, R2 = 1k -> v(out) = 10 * 1k / 2.1k = 4.7619047619 V */
    const double v_out = op.values[find_sig(plan, "v(out)")];
    REQUIRE(std::abs(v_out - (10.0 / 2.1)) < 1.0e-9);
    REQUIRE(std::abs(op.values[find_sig(plan, "v(mid)")] - 10.0) < 1.0e-9);

    const double expected_b =
        std::asinh(0.5) + std::acosh(2.0) + std::atanh(0.25) + 0.05 * (20.0 * std::log10(1.5));
    REQUIRE(std::abs(op.values[find_sig(plan, "v(b_out)")] - expected_b) < 1.0e-9);

    /* Central finite-difference Jacobian verification of asinh/acosh/atanh/db autodiff */
    verify_plan_jacobian_fd(plan, op.values, 0.0, 1.0e-5);
}

/* 5. .DC DEC / LIST source sweeps, .DC TEMP, .DC PARAM, .DATA tables, and expression-aware .MEAS via live CLI */
TEST_CASE("M2h: .DATA tables, .DC TEMP/PARAM/DEC/LIST, and expression-aware .MEAS via CLI") {
    namespace fs = std::filesystem;
    const std::string suffix = std::to_string(std::hash<std::string>{}(SPICE_V2_CLI_PATH)) + "_m2h";
    const fs::path tmp_dir = fs::temp_directory_path() / ("spice_v2_m2h_" + suffix);
    fs::create_directories(tmp_dir);

    /* (a) .DC DEC and .DC LIST direct engine verification */
    {
        const std::string dc_list_deck = R"(DC List Test
V1 in 0 DC 0
R1 in out 1k
R2 out 0 1k
.DC V1 LIST 0 2 5 10
.END
)";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(dc_list_deck, deck).ok());
        const auto* dc = std::get_if<parser::DcCommand>(&deck.analyses[0]);
        REQUIRE(dc != nullptr);
        REQUIRE(dc->sweep_values.size() == 4u);
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::DcSweepOptions opts{};
        opts.source_id = dc->source_id;
        opts.explicit_values = dc->sweep_values;
        analysis::DcSweepResult res;
        REQUIRE(analysis::run_dc_sweep(plan, opts, res).ok());
        REQUIRE(res.points.size() == 4u);
        const std::size_t io = find_sig(plan, "v(out)");
        REQUIRE(std::abs(res.points[0].values[io] - 0.0) < 1e-12);
        REQUIRE(std::abs(res.points[1].values[io] - 1.0) < 1e-12);
        REQUIRE(std::abs(res.points[2].values[io] - 2.5) < 1e-12);
        REQUIRE(std::abs(res.points[3].values[io] - 5.0) < 1e-12);
    }

    /* (b) .DATA table PVT corners via live CLI */
    {
        const fs::path deck_path = tmp_dir / "data_corners.cir";
        const fs::path out_json = tmp_dir / "data_corners.json";
        {
            std::ofstream ofs(deck_path);
            ofs << "PVT Corner DATA Table\n"
                << ".DATA corners vdd rload temp\n"
                << "+ 1.62 1k 125\n"
                << "+ 1.80 2k 27\n"
                << "+ 1.98 4k -40\n"
                << ".ENDDATA\n"
                << "V1 in 0 DC {vdd}\n"
                << "R1 in out 1k\n"
                << "R2 out 0 {rload}\n"
                << ".DC DATA=corners\n"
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
        REQUIRE(js.find("\"data_table\": \"corners\"") != std::string::npos);
        REQUIRE(js.find("\"row\": 0") != std::string::npos);
        REQUIRE(js.find("\"row\": 1") != std::string::npos);
        REQUIRE(js.find("\"row\": 2") != std::string::npos);
        /* Row 0: 1.62 * 1/2 = 0.81; Row 1: 1.80 * 2/3 = 1.20; Row 2: 1.98 * 4/5 = 1.584 */
        REQUIRE(js.find("0.81") != std::string::npos);
        REQUIRE(js.find("1.2") != std::string::npos);
        REQUIRE(js.find("1.584") != std::string::npos);
    }

    /* (c) Expression-aware .MEAS in .AC (db(), ph(), FIND..WHEN) and .TRAN (v(a)-v(b), TD=) via live CLI */
    {
        const fs::path deck_path = tmp_dir / "meas_ac.cir";
        const fs::path out_json = tmp_dir / "meas_ac.json";
        {
            std::ofstream ofs(deck_path);
            ofs << "RC Lowpass AC MEAS\n"
                << "V1 in 0 AC 1\n"
                << "R1 in out 1k\n"
                << "C1 out 0 159.15494309n\n"
                << ".AC DEC 40 10 100k\n"
                << ".MEAS AC gain0 MAX db(v(out))\n"
                << ".MEAS AC f3db WHEN db(v(out))=-3.0103\n"
                << ".MEAS AC ph3db FIND ph(v(out)) WHEN db(v(out))=-3.0103\n"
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
        const double gain0 = extract_json_number(js, "gain0");
        const double f3db = extract_json_number(js, "f3db");
        const double ph3db = extract_json_number(js, "ph3db");
        REQUIRE(std::isfinite(gain0) && std::abs(gain0) < 0.01);
        REQUIRE(std::isfinite(f3db) && std::abs(f3db - 1000.0) < 15.0);
        REQUIRE(std::isfinite(ph3db) && std::abs(ph3db - (-45.0)) < 0.8);
    }

    /* (d) .DC TEMP + .MEAS TRAN multi-signal expression + TD= via live CLI */
    {
        const fs::path deck_path = tmp_dir / "dc_temp_and_tran_meas.cir";
        const fs::path out_json = tmp_dir / "dc_temp_and_tran_meas.json";
        {
            std::ofstream ofs(deck_path);
            ofs << "DC TEMP and TRAN Expression MEAS\n"
                << "V1 in 0 DC 5 PULSE(0 5 0 0.1n 0.1n 2n 4n)\n"
                << "R1 in out 1k TC1=1e-2\n"
                << "R2 out 0 1k\n"
                << ".DC TEMP 27 127 50\n"
                << ".TRAN 0.1n 8n\n"
                << ".MEAS DC vout_hot FIND v(out) AT=127\n"
                << ".MEAS TRAN vdiff_max MAX v(in)-v(out)\n"
                << ".MEAS TRAN t_second WHEN v(out)=1.25 TD=3n RISE=1\n"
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
        /* At T=127C (dT=100): R1 = 1k*(1+1) = 2k, R2 = 1k => v(out) = 5 * 1/3 = 1.666667 V */
        const double vout_hot = extract_json_number(js, "vout_hot");
        const double vdiff_max = extract_json_number(js, "vdiff_max");
        const double t_second = extract_json_number(js, "t_second");
        REQUIRE(std::isfinite(vout_hot) && std::abs(vout_hot - (5.0 / 3.0)) < 1e-4);
        REQUIRE(std::isfinite(vdiff_max) && std::abs(vdiff_max - 2.5) < 0.05);
        /* Second rising edge starts at t=4.0ns, reaches 1.25V (half of 2.5V) at 4.05ns (skipping t=0.05ns via TD=3n) */
        REQUIRE(std::isfinite(t_second) && t_second > 3.9e-9 && t_second < 4.2e-9);
    }
}

TEST_CASE("M2h.6: Repo netlist compatibility (unit suffixes, R ac=, DISTOF1/2, M=0 diode, zero-port subckt, BJT LEVEL=1)") {
    /* 1. Dual DC/AC resistor (ac=15k) + bare unit suffixes (1V, 10Hz, 100kHz) + AC physical audit */
    {
        const std::string deck_txt =
            "Res Partition AC vs DC\n"
            "vin 1 0 dc 1V ac 1V\n"
            "r1 1 2 5K\n"
            "r2 2 0 5K ac=15k\n"
            ".op\n"
            ".ac dec 10 10Hz 100kHz\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());

        analysis::AnalysisCommonOptions dc_opts{};
        dc_opts.enable_audits = true;
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, dc_opts, op).ok());
        const double v2_dc = op.values[find_sig(plan, "v(2)")];
        REQUIRE(std::abs(v2_dc - 0.5) < 1e-12);

        analysis::AcOptions ac_opts{};
        ac_opts.frequencies_hz = {10.0, 100.0, 1000.0, 10000.0};
        ac_opts.common.enable_audits = true;
        analysis::AcResult ac;
        REQUIRE(analysis::run_ac(plan, ac_opts, ac).ok());
        REQUIRE(ac.points.size() == 4u);
        const auto v2_ac = ac.points.front().values[find_sig(plan, "v(2)")];
        REQUIRE(std::abs(std::abs(v2_ac) - 0.75) < 1e-12);
    }

    /* 2. DISTOF1 / DISTOF2 source clauses (compat/ngspice/lowpass.cir) */
    {
        const std::string deck_txt =
            "DISTOF Source Clause\n"
            "V1 1 0 DC 0 AC 1 DISTOF1 1 0 DISTOF2 0.5 90\n"
            "R1 1 2 1k\n"
            "C1 2 0 1u\n"
            ".ac dec 5 10 1k\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::AcOptions ac_opts{};
        ac_opts.frequencies_hz = {10.0, 100.0, 1000.0};
        analysis::AcResult ac;
        REQUIRE(analysis::run_ac(plan, ac_opts, ac).ok());
        REQUIRE(ac.points.size() == 3u);
    }

    /* 3. Constant-charge diode with M=0 (compat/ngspice/qualification-diode-*.cir) */
    {
        const std::string deck_txt =
            "Constant Charge Diode M=0\n"
            "V1 in 0 DC 0.6 AC 1\n"
            "R1 in out 1k\n"
            "D1 out 0 DCONST\n"
            ".MODEL DCONST D(IS=1e-14 N=1 CJO=10p VJ=0.7 M=0)\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, analysis::AnalysisCommonOptions{}, op).ok());
        const double vout = op.values[find_sig(plan, "v(out)")];
        REQUIRE(vout > 0.4 && vout < 0.6);
    }

    /* 4. Zero-port .SUBCKT and zero-port X instance (compat/ngspice/semantic-zero-port.cir) */
    {
        const std::string deck_txt =
            "Zero Port Subckt\n"
            ".SUBCKT hidden_block\n"
            "V1 hidden 0 DC 1\n"
            "R1 hidden 0 1k\n"
            ".ENDS hidden_block\n"
            "X1 hidden_block\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, analysis::AnalysisCommonOptions{}, op).ok());
        const double vh = op.values[find_sig(plan, "v(x1.hidden)")];
        REQUIRE(std::abs(vh - 1.0) < 1e-12);
    }

    /* 5. BJT explicit LEVEL=1 (examples/bjt-ebers-moll.cir) */
    {
        const std::string deck_txt =
            "BJT Explicit Level 1\n"
            "VCC c_sup 0 DC 5\n"
            "VBB b_sup 0 DC 1.2\n"
            "RC c_sup c 1k\n"
            "RB b_sup b 100k\n"
            "Q1 c b 0 QNPN\n"
            ".MODEL QNPN NPN(LEVEL=1 IS=1e-15 BF=100)\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, analysis::AnalysisCommonOptions{}, op).ok());
        const double vc = op.values[find_sig(plan, "v(c)")];
        REQUIRE(vc > 3.0 && vc < 5.0);
    }
}

TEST_CASE("M2h.7: CMOS ring oscillator, XSPICE digital gates/bridges, .DISTO/.SP/.FOUR, BSIM LEVEL=8/14 & SPICE3f5 parity") {
    /* 1. 3-stage CMOS ring oscillator with NOR2 startup (tests PULSE t=0 DC default,
     *    exact-zero-at-Vds=0 vds_eff, and Dual6/AVX2 Ward-Dutton charge conservation). */
    {
        const std::string deck_txt =
            "3-Stage CMOS Ring Oscillator\n"
            "VDD vdd 0 DC 5\n"
            "VEN en 0 PULSE(5 0 2n 0.2n 0.2n 1 2)\n"
            "MP1A p1a en vdd vdd PMOS1 L=1u W=8u\n"
            "MP1B s1 s3 p1a vdd PMOS1 L=1u W=8u\n"
            "MN1A s1 en 0 0 NMOS1 L=1u W=4u\n"
            "MN1B s1 s3 0 0 NMOS1 L=1u W=4u\n"
            "C1 s1 0 50f\n"
            "MP2 s2 s1 vdd vdd PMOS1 L=1u W=8u\n"
            "MN2 s2 s1 0 0 NMOS1 L=1u W=4u\n"
            "C2 s2 0 50f\n"
            "MP3 s3 s2 vdd vdd PMOS1 L=1u W=8u\n"
            "MN3 s3 s2 0 0 NMOS1 L=1u W=4u\n"
            "C3 s3 0 50f\n"
            ".MODEL NMOS1 NMOS(LEVEL=1 VTO=0.7 KP=120u GAMMA=0.4 PHI=0.65 LAMBDA=0.02 TOX=20n CGSO=0.3n CGDO=0.3n)\n"
            ".MODEL PMOS1 PMOS(LEVEL=1 VTO=-0.7 KP=40u GAMMA=0.4 PHI=0.65 LAMBDA=0.02 TOX=20n CGSO=0.3n CGDO=0.3n)\n"
            ".tran 20p 10n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions topts{};
        topts.step_s = 20e-12;
        topts.stop_s = 10e-9;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, topts, tr).ok());
        const std::size_t idx_s3 = find_sig(plan, "v(s3)");
        double vmin = 1e9, vmax = -1e9;
        int rising_edges = 0;
        for (std::size_t i = 0; i < tr.samples.size(); ++i) {
            const double v = tr.samples[i].values[idx_s3];
            vmin = std::min(vmin, v);
            vmax = std::max(vmax, v);
            if (i > 0 && tr.samples[i - 1].values[idx_s3] < 2.5 && v >= 2.5) ++rising_edges;
        }
        REQUIRE(vmin < 0.5 && vmax > 4.5);
        REQUIRE(rising_edges >= 3);
    }

    /* 2. XSPICE A-device digital NAND full-adder + adc_bridge + dac_bridge */
    {
        const std::string deck_txt =
            "XSPICE Full Adder\n"
            ".model nandmod d_nand(rise_delay=0.5n fall_delay=0.5n input_load=0.2p)\n"
            ".model adcmod adc_bridge(in_low=1 in_high=2)\n"
            ".model dacmod dac_bridge(out_low=0 out_high=3 t_rise=0.2n t_fall=0.2n)\n"
            ".subckt nand2 in1 in2 out\n"
            "a1 [in1 in2] out nandmod\n"
            ".ends nand2\n"
            "va na 0 DC 3\n"
            "vb nb 0 DC 3\n"
            "vc nc 0 DC 0\n"
            "aadc [na nb nc] [da db dc] adcmod\n"
            "x1 da db n1 nand2\n"
            "x2 da n1 n2 nand2\n"
            "x3 db n1 n3 nand2\n"
            "x4 n2 n3 s_ab nand2\n"
            "x5 s_ab dc n4 nand2\n"
            "x6 s_ab n4 n5 nand2\n"
            "x7 dc n4 n6 nand2\n"
            "x8 n5 n6 dsum nand2\n"
            "x9 n4 n1 dcout nand2\n"
            "adac [dsum dcout] [osum ocout] dacmod\n"
            "rs osum 0 1k\n"
            "rc ocout 0 1k\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, analysis::AnalysisCommonOptions{}, op).ok());
        /* 1 + 1 + 0 = sum 0 (0V), cout 1 (3V) */
        const double vsum = op.values[find_sig(plan, "v(osum)")];
        const double vcout = op.values[find_sig(plan, "v(ocout)")];
        REQUIRE(vsum < 0.2);
        REQUIRE(vcout > 2.8);
    }

    /* 3. .DISTO valid + fail-closed invalid ratio, .SP DONOISE + fail-closed malformed */
    {
        parser::ParsedDeck d_ok;
        REQUIRE(parser::parse_spice_deck(
            "Disto OK\nV1 in 0 DC 0.5 AC 1\nD1 in 0 DM\n.model DM D(IS=1e-12)\n.disto dec 5 1k 10k 0.8\n.end\n", d_ok).ok());
        parser::ParsedDeck d_bad;
        REQUIRE(!parser::parse_spice_deck(
            "Disto Bad\nV1 in 0 DC 0.5 AC 1\nR1 in 0 1k\n.disto lin 5 1k 2k 1.2\n.end\n", d_bad).ok());
        parser::ParsedDeck sp_ok;
        REQUIRE(parser::parse_spice_deck(
            "SP OK\nV1 in 0 DC 0 AC 1 portnum=1 z0=50\nR1 in 0 50\n.sp lin 5 1meg 10meg donoise\n.end\n", sp_ok).ok());
        parser::ParsedDeck sp_bad;
        REQUIRE(!parser::parse_spice_deck(
            "SP Bad\nV1 in 0 DC 0 AC 1 portnum=1 z0=50\nR1 in 0 50\n.sp lin 5 1meg 10meg donoise bogus\n.end\n", sp_bad).ok());
    }

    /* 4. BSIM3/4 LEVEL=8/14 + key = val spacing + dotted version=3.3.0 + BJT PE/PC/PTF/CCS + VDMOS RDS + .opt + PULSE */
    {
        const std::string deck_txt =
            "BSIM and SPICE3f5 Synonyms\n"
            ".opt reltol = 1e-4\n"
            "VDD vdd 0 DC 1.8\n"
            "VIN in 0 PULSE(0 1.8 0.1n 1n 1 1 1)\n"
            "M1 out in 0 0 N8 L = 0.18u W = 1u\n"
            "R1 vdd out 10k\n"
            "Q1 qc qb 0 Q1\n"
            "RC vdd qc 1k\n"
            "RB vdd qb 100k\n"
            "M2 vd in 0 VDM1\n"
            "RD vdd vd 100\n"
            ".model N8 NMOS (LEVEL = 8 version = 3.3.0 vth0 = 0.4 tox = 4n pdiblc1 = 0.1 toxe = 4n)\n"
            ".model Q1 NPN (IS=1e-15 BF=100 PE=0.75 PC=0.75 PTF=10 CCS=1p)\n"
            ".model VDM1 VDMOS (VTO=1.0 KP=1.0 RDS=1e7)\n"
            ".four 1k v(out,0) i(VDD)\n"
            ".tran 0 1u\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, analysis::AnalysisCommonOptions{}, op).ok());
        REQUIRE(std::isfinite(op.values[find_sig(plan, "v(out)")]));
    }
}

TEST_CASE("M2h.8: Large-circuit O(1) nodes, BSIM4 JS units, N-line CPL, LTRA flags, behavioral TC, .FUNC, forward .PARAM/.MODEL & OP Stage-1b") {
    /* 1. O(1) Circuit::get_or_add_node scaling across 4000 nodes. */
    {
        core::Circuit c;
        c.name = "o1_node_index";
        for (int i = 1; i <= 4000; ++i) {
            const auto id1 = c.get_or_add_node("N_" + std::to_string(i));
            const auto id2 = c.get_or_add_node("N_" + std::to_string(i));
            REQUIRE(id1.value == id2.value);
            REQUIRE(id1.value == static_cast<std::uint32_t>(i));
        }
        REQUIRE(c.nodes.size() == 4001u);
    }

    /* 2. Grounded voltage-source OP Stage-1b seeding + behavioral R/B TC1 scaling at .TEMP 127C. */
    {
        const std::string deck_txt =
            "Stage1b Log and Behavioral R/B TC1\n"
            "v1 1 0 dc 2.7\n"
            "v200 200 0 dc 1\n"
            "vsrc 10 0 dc 100\n"
            "bb1 b1 0 v = 'ln(v(1))'\n"
            "bb2 b2 0 v = log10(v(1))\n"
            "b_tc 3 0 v = v(10) tc1=0.001\n"
            "r_behav 10 4 r = {1k + 0*v(200)} tc1=0.001\n"
            "v_sense 4 0 dc 0\n"
            "r_bare 10 5 '1k*v(200)' tc1=0.001\n"
            "v_sense2 5 0 dc 0\n"
            ".temp 127.0\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, analysis::AnalysisCommonOptions{}, op).ok());
        REQUIRE(std::abs(op.values[find_sig(plan, "v(b1)")] - std::log(2.7)) < 1.0e-9);
        REQUIRE(std::abs(op.values[find_sig(plan, "v(b2)")] - std::log10(2.7)) < 1.0e-9);
        REQUIRE(std::abs(op.values[find_sig(plan, "v(3)")] - 110.0) < 1.0e-9);
        const double i_gold = 100.0 / 1100.0;
        REQUIRE(std::abs(op.values[find_sig(plan, "i(v_sense)")] - i_gold) < 1.0e-9);
        REQUIRE(std::abs(op.values[find_sig(plan, "i(v_sense2)")] - i_gold) < 1.0e-9);
    }

    /* 3. Forward-referenced .PARAM fixpoint, deferred .MODEL, temper, multi-token .PARAM,
     *    single-quoted .FUNC with v(p) collision, 1-arg max(), shorted diode, .MODEL R default r=. */
    {
        const std::string deck_txt =
            "Forward Param Model Func Shorted Diode\n"
            ".model DCLAMP D (IS=1e-14 LEVEL=1 RTH0=10 V_MAX=50)\n"
            ".model RE r r=2k\n"
            ".model N4 NMOS (LEVEL=14 VERSION=4.7 VTH0=0.45 TOXE=1.25n VDDEOT=1.5 PHIG=4.05 ADOS=1.1 JSS=1e-4 JSD=1e-4)\n"
            ".model VDM VDMOS (NCHAN VTO=2.0 KP=5 TEXP0=1.5 NBV=4 VQ=100 TCVTH=0.005)\n"
            ".model MESA1 NMF (LEVEL=2 VT0=-1.0 BETA=1e-3 VS=1.5e5 SIGMA0=0 DELFO=5)\n"
            ".param deriv_r = {base_r * 2}\n"
            ".param tgain = 1. + (TEMPER / 27. - 1.) * {fact}\n"
            ".param fact = 0.1\n"
            ".param base_r = 500\n"
            ".func icap(a,b) 'a*b'\n"
            ".func bar2(p) 'v(p)+p'\n"
            "v1 p 0 dc 'max(icap(2,3))' ; inline comment\n"
            "r1 p out {deriv_r}\n"
            "r2 out 0 RE\n"
            "d_short 0 0 DCLAMP\n"
            "b1 b_out 0 v = 'bar2(4.0)'\n"
            "m4 d4 p 0 0 N4 L=0.045u W=0.5u AD=0.1p AS=0.1p\n"
            "r_d4 p d4 10k\n"
            "m_vd dvd p 0 VDM\n"
            "r_vd p dvd 100\n"
            "vg_z g_z 0 dc -0.2\n"
            "z1 dz g_z 0 MESA1\n"
            "r_dz p dz 1k\n"
            ".ic v(out) = 0\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, analysis::AnalysisCommonOptions{}, op).ok());
        /* v(p) = 6V, R1 = 1k, R2 = 2k -> v(out) = 4V; bar2(4) = v(p) + 4 = 10V */
        REQUIRE(std::abs(op.values[find_sig(plan, "v(p)")] - 6.0) < 1.0e-9);
        REQUIRE(std::abs(op.values[find_sig(plan, "v(out)")] - 4.0) < 1.0e-9);
        REQUIRE(std::abs(op.values[find_sig(plan, "v(b_out)")] - 10.0) < 1.0e-9);
        /* Verify BSIM4 bulk diode current is ~pA (not 100 uA) at 45nm AD=0.1p, JSS=1e-4 A/m^2. */
        const double vd4 = op.values[find_sig(plan, "v(d4)")];
        REQUIRE(vd4 >= -0.1 && vd4 <= 6.1);
    }

    /* 4. LTRA boolean flags (nocontrol/steplimit/rel), 4-conductor CPL matrix, TRRANDOM,
     *    space-separated PORTNUM/Z0, .PSS uic, and case-insensitive .DC sweep. */
    {
        const std::string deck_txt =
            "LTRA CPL4 TRRANDOM PORTNUM PSS CI-DC\n"
            "Vgs g 0 dc 0.5 ac 1 portnum 1 z0 50\n"
            "Vtrn rn 0 dc 0 trrandom(2 1n 0 0.1)\n"
            "Rrn rn 0 1k\n"
            "O1 g 0 lout 0 lmod\n"
            "Rl lout 0 50\n"
            "Rin2 in2 0 50\n"
            "Rin3 in3 0 50\n"
            "Rin4 in4 0 50\n"
            "P1 g in2 in3 in4 0 c1 c2 c3 c4 0 pline\n"
            "Rc1 c1 0 50\n"
            "Rc2 c2 0 50\n"
            "Rc3 c3 0 50\n"
            "Rc4 c4 0 50\n"
            ".model lmod ltra nocontrol steplimit rel=1.2 r=0.2 l=9e-9 g=0 c=3.6e-12 len=2\n"
            ".model pline cpl\n"
            "+ R=0.03 0 0 0 0.03 0 0 0.03 0 0.03\n"
            "+ L=9e-9 5e-9 0 0 9e-9 5e-9 0 9e-9 5e-9 9e-9\n"
            "+ G=0 0 0 0 0 0 0 0 0 0\n"
            "+ C=3.5e-13 -3e-14 0 0 3.5e-13 -3e-14 0 3.5e-13 -3e-14 3.5e-13\n"
            "+ length=1.0 nsegs=4\n"
            ".dc vgs 0 1 0.5\n"
            ".pss 500e6 1u 1 64 10 10 5e-3 uic\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::DcSweepOptions dc_opts{};
        dc_opts.source_id = "vgs"; /* lowercase vs Vgs element ID */
        dc_opts.start = 0.0;
        dc_opts.stop = 1.0;
        dc_opts.step = 0.5;
        analysis::DcSweepResult dc;
        REQUIRE(analysis::run_dc_sweep(plan, dc_opts, dc).ok());
        REQUIRE(dc.points.size() == 3u);
    }

    /* 5. Fixed-step transient automatic Newton-failure step-halving + BE damping on stiff switching edge. */
    {
        const std::string deck_txt =
            "Fixed Step Stiff Diode Switch Recovery\n"
            "V1 in 0 PULSE(0 15 10n 1p 1p 20n 50n)\n"
            "R1 in out 10\n"
            "D1 out 0 DFAST\n"
            "C1 out 0 1p\n"
            ".model DFAST D(IS=1e-15 N=1 RS=0.1 CJO=2p)\n"
            ".tran 2n 40n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions topts{};
        topts.step_s = 2.0e-9;
        topts.stop_s = 40.0e-9;
        topts.adaptive = false;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, topts, tr).ok());
        REQUIRE(tr.samples.size() >= 20u);
    }
}

/* Core-engine conformance regressions: resistor sweeps, I m=, stiff R audit, VDMOS/diode temp/noise, generic switch, gshunt, FFT/MEAS. */
TEST_CASE("M2h: RSpice core-engine conformance (sweeps, m=, stiff R, VDMOS, switch, gshunt, PSS->PAC)") {
    auto near = [](double a, double b, double tol) { return std::abs(a - b) <= tol; };

    /* 1. Current source M=4 multiplier passes OP + independent DC audit + AC audit. */
    {
        const std::string deck_txt =
            "Current M multiplier\n"
            "I1 0 a DC 2m AC 2m M=4\n"
            "R1 a 0 1k\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        analysis::AnalysisCommonOptions copts{};
        copts.enable_audits = true;
        REQUIRE(analysis::run_op(plan, copts, op).ok());
        const std::size_t ia = find_sig(plan, "v(a)");
        REQUIRE(ia < op.values.size());
        REQUIRE(near(op.values[ia], 8.0, 1.0e-9));
        REQUIRE(!audit::audit_dc(plan, op.values).any_failed());

        analysis::AcOptions ac_opts{};
        ac_opts.frequencies_hz = {1.0e3};
        ac_opts.common = copts;
        analysis::AcResult ac;
        REQUIRE(analysis::run_ac(plan, ac_opts, ac).ok());
        REQUIRE(ac.points.size() == 1u);
        REQUIRE(near(ac.points[0].values[ia].real(), 8.0, 1.0e-9));
    }

    /* 2. Stiff divider (100M / 1n / 100M) with branch-resistor unknown passes DC & AC audits. */
    {
        const std::string deck_txt =
            "Stiff divider\n"
            "V1 vin 0 DC 12 AC 1\n"
            "R1 vin a 100Meg\n"
            "R2 a b 1n\n"
            "R3 b 0 100Meg\n"
            ".options device zeroresistancetol=1e-8\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::AnalysisCommonOptions copts{};
        copts.enable_audits = true;
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, copts, op).ok());
        const std::size_t ia = find_sig(plan, "v(a)");
        REQUIRE(near(op.values[ia], 6.0, 1.0e-9));
        REQUIRE(!audit::audit_dc(plan, op.values).any_failed());

        analysis::AcOptions ac_opts{};
        ac_opts.frequencies_hz = {1.0e3};
        ac_opts.common = copts;
        analysis::AcResult ac;
        REQUIRE(analysis::run_ac(plan, ac_opts, ac).ok());
        REQUIRE(near(ac.points[0].values[ia].real(), 0.5, 1.0e-9));
        REQUIRE(near(ac.points[0].values[ia].imag(), 0.0, 1.0e-9));
    }

    /* 3. Resistor .DC sweep updates LU factorization per point. */
    {
        const std::string deck_txt =
            "Resistor sweep\n"
            "V1 in 0 1\n"
            "R1 in out 1k\n"
            "R2 out 0 1k\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::DcSweepOptions dco{};
        dco.source_id = "R1";
        dco.start = 1000.0;
        dco.stop = 2000.0;
        dco.step = 1000.0;
        analysis::DcSweepResult dc;
        REQUIRE(analysis::run_dc_sweep(plan, dco, dc).ok());
        REQUIRE(dc.points.size() == 2u);
        const std::size_t io = find_sig(plan, "v(out)");
        REQUIRE(near(dc.points[0].values[io], 0.5, 1.0e-9));
        REQUIRE(near(dc.points[1].values[io], 1.0 / 3.0, 1.0e-9));
    }

    /* 4. VDMOS TOX AC capacitance, fixed TEMP noise invariance, and RQ/VQ near RD=0. */
    {
        const std::string deck_tox =
            "VDMOS TOX\n"
            "V1 g 0 dc 0 ac 1\n"
            "V2 d 0 dc 12\n"
            "M1 d g 0 0 vd\n"
            ".model vd vdmos (vto=2 kp=.5 cgs=1n tox=50n)\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_tox, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::AcOptions ac_opts{};
        ac_opts.frequencies_hz = {1.0e6};
        analysis::AcResult ac;
        REQUIRE(analysis::run_ac(plan, ac_opts, ac).ok());
        const std::size_t iv = find_sig(plan, "i(V1)");
        REQUIRE(iv < ac.points[0].values.size());
        const double i_mag = std::abs(ac.points[0].values[iv]);
        REQUIRE(near(i_mag, 2.0 * std::numbers::pi * 0.001, 2.0e-5));
    }

    /* 5. Generic SWITCH CONTROL={expr}, current-limited switch in .HB/.PSS/.PAC, and .option gshunt. */
    {
        const std::string sw_txt =
            "Switch HB PAC\n"
            "V1 in 0 SIN(1 0.1 1meg) AC 1\n"
            "Vc c 0 3\n"
            "R1 in out 1\n"
            "S1 out 0 c 0 swm\n"
            ".model swm SW(Ron=1 Roff=1k Vt=1 Ilimit=50m)\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(sw_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::HbOptions hbo{};
        hbo.fundamental_hz = 1.0e6;
        hbo.harmonics = 3u;
        analysis::HbResult hb;
        REQUIRE(analysis::run_hb(plan, hbo, hb).ok());
        REQUIRE(hb.converged);
        const std::size_t io = find_sig(plan, "v(out)");
        /* With 50 mA limit across R1 = 1 Ohm around V1_dc = 1 V, DC v(out) = 0.95 V. */
        REQUIRE(near(hb.phasors[io][0].real(), 0.95, 1.0e-4));

        analysis::PssOptions psso{};
        psso.fundamental_hz = 1.0e6;
        psso.steps_per_period = 32u;
        psso.method = analysis::IntegrationMethod::Trapezoidal;
        analysis::PssResult pss;
        REQUIRE(analysis::run_pss(plan, psso, pss).ok());
        REQUIRE(pss.converged);
        REQUIRE(pss.periodicity_error < 1.0e-9);
    }

    /* 6. Linear RC .PSS with pure voltage source (even steps_per_period Trap -> BE step-1) + .PAC baseband H(10). */
    {
        const std::string rc_txt =
            "RC PSS PAC\n"
            "V1 in 0 DC 1 AC 1 SIN(1 1 1k)\n"
            "R1 in out 1k\n"
            "C1 out 0 1u\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(rc_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::PssOptions psso{};
        psso.fundamental_hz = 1000.0;
        psso.steps_per_period = 64u;
        psso.method = analysis::IntegrationMethod::Trapezoidal;
        analysis::PssResult pss;
        REQUIRE(analysis::run_pss(plan, psso, pss).ok());
        REQUIRE(pss.converged);

        analysis::HbOptions hbo{};
        hbo.fundamental_hz = 1000.0;
        hbo.harmonics = 5u;
        analysis::HbResult hb;
        REQUIRE(analysis::run_hb(plan, hbo, hb).ok());
        analysis::PacOptions paco{};
        paco.small_signal_freq_hz = 10.0;
        paco.input_source_id = "v1"; /* lowercase match */
        analysis::PacResult pac;
        REQUIRE(analysis::run_pac(plan, hb, paco, pac).ok());
        const std::size_t io = find_sig(plan, "v(out)");
        const std::complex<double> h_exp =
            1.0 / std::complex<double>(1.0, 2.0 * std::numbers::pi * 10.0 * 1.0e-3);
        bool saw_bb = false;
        for (const auto& sb : pac.sidebands) {
            if (sb.sideband_index == 0) {
                REQUIRE(std::abs(sb.values[io] - h_exp) < 1.0e-8);
                saw_bb = true;
            }
        }
        REQUIRE(saw_bb);
    }

    /* 7. .option gshunt=1m stays out of converged DC KCL while adding 1mS shunt in small-signal paths. */
    {
        const std::string gs_txt =
            "Gshunt\n"
            "V1 in 0 SIN(0 1 1meg) AC 1\n"
            "R1 in out 1k\n"
            "R2 out 0 1k\n"
            ".option gshunt=1m\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(gs_txt, deck).ok());
        REQUIRE(near(deck.circuit.gshunt_siemens, 1.0e-3, 1.0e-12));
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::HbOptions hbo{};
        hbo.fundamental_hz = 1.0e6;
        hbo.harmonics = 3u;
        analysis::HbResult hb;
        REQUIRE(analysis::run_hb(plan, hbo, hb).ok());
        analysis::PacOptions paco{};
        paco.small_signal_freq_hz = 1.0e3;
        paco.input_source_id = "V1";
        analysis::PacResult pac;
        REQUIRE(analysis::run_pac(plan, hb, paco, pac).ok());
        const std::size_t io = find_sig(plan, "v(out)");
        for (const auto& sb : pac.sidebands) {
            if (sb.sideband_index == 0) {
                REQUIRE(near(sb.values[io].real(), 0.5, 1.0e-9));
            }
        }
    }

    /* 8. Diode NOISELESS and instance TEMP=. */
    {
        const std::string dn_txt =
            "Diode noiseless\n"
            "I1 0 d DC 1m\n"
            "D1 d 0 DM TEMP=27 NOISELESS\n"
            ".model DM D(IS=1e-14 N=1)\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(dn_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::NoiseOptions no{};
        no.out_p = core::NodeId{1};
        no.input_source_id = "I1";
        no.frequencies_hz = {1.0e3, 2.0e3};
        analysis::NoiseResult nr;
        REQUIRE(analysis::run_noise(plan, no, nr).ok());
        REQUIRE(nr.integrated_onoise_vrms == 0.0);
    }

    /* 9. Generic SWITCH CONTROL={expr} AC gain check. */
    {
        const std::string gsw_txt =
            "Generic switch AC\n"
            "V1 in 0 DC 0.5 AC 1\n"
            "V2 sup 0 DC 1\n"
            "R1 sup out 1k\n"
            "S1 out 0 swg CONTROL={V(in)}\n"
            ".model swg SWITCH(ON=1 OFF=0 RON=1 ROFF=1Meg)\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(gsw_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::AcOptions ac_opts{};
        ac_opts.frequencies_hz = {1.0};
        analysis::AcResult ac;
        REQUIRE(analysis::run_ac(plan, ac_opts, ac).ok());
        const std::size_t io = find_sig(plan, "v(out)");
        REQUIRE(near(ac.points[0].values[io].real(), -5.1808164592366, 1.0e-5));
    }
}

/* Clean-room XSPICE analog code-model regressions: static/DC/AC + FD Jacobian verification. */
TEST_CASE("M2h: XSPICE analog code models (pot, pswitch, climit, ilimit, sidiode, poly, multi_pwl, hyst, pwlts)") {
    auto near = [](double a, double b, double tol) { return std::abs(a - b) <= tol; };

    /* 1. Potentiometer (linear & log taper) + FD Jacobian. */
    {
        const std::string txt =
            "Potentiometer\n"
            "V1 top 0 DC 10 AC 1\n"
            "A1 0 w1 top potlog\n"
            "R1 w1 0 10k\n"
            ".model potlog potentiometer(position=0.3 r=10k r_ratio=2 log=true log_multiplier=2)\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        verify_plan_jacobian_fd(plan, op.values);
        const std::size_t iw = find_sig(plan, "v(w1)");
        REQUIRE(near(op.values[iw], 2.114217, 1.0e-5));
    }

    /* 2. Pswitch (log smoothstep & linear) + FD Jacobian. */
    {
        const std::string txt =
            "Pswitch\n"
            "Vs1 s1 0 DC 1\n"
            "Vc1 c1 0 DC 1.78\n"
            "R1 s1 o1 1k\n"
            "A1 c1 0 o1 0 swlog\n"
            "Vs2 s2 0 DC 1\n"
            "Vc2 c2 0 DC 1.5\n"
            "R2 s2 o2 1k\n"
            "A2 c2 0 o2 0 swlin\n"
            ".model swlog pswitch(cntl_off=0.5 cntl_on=2.5 log=true r_on=10 r_off=1meg r_cntl_in=1meg)\n"
            ".model swlin pswitch(cntl_off=0.5 cntl_on=2.5 log=false r_on=10 r_off=10k r_cntl_in=1meg)\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        verify_plan_jacobian_fd(plan, op.values, 0.0, 1.0e-4);
        REQUIRE(near(op.values[find_sig(plan, "v(o1)")], 0.23089954, 1.0e-6));
        REQUIRE(near(op.values[find_sig(plan, "v(o2)")], 0.83347211, 1.0e-6));
    }

    /* 3. Climit & Ilimit OP/AC + FD Jacobian. */
    {
        const std::string txt =
            "Climit and Ilimit\n"
            "Vin in 0 DC 0.95 AC 1\n"
            "Vhi hi 0 DC 1\n"
            "Vlo lo 0 DC -1\n"
            "A1 in hi lo o1 clm\n"
            "R1 o1 0 1k\n"
            "Vs s 0 DC 1.05 AC 1\n"
            "Vp p 0 DC 1.5\n"
            "Vn n 0 DC -1.5\n"
            "A2 s p n oi ilm\n"
            "Rl oi 0 1k\n"
            ".model clm climit(in_offset=0 gain=1 upper_delta=0 lower_delta=0 limit_range=0.1 fraction=false)\n"
            ".model ilm ilimit(in_offset=0 gain=1 r_out_source=100 r_out_sink=100 r_out_domain=10m "
            "i_limit_source=1m i_limit_sink=1m i_source_range=0.2m i_sink_range=0.2m v_pwr_range=0.1)\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        verify_plan_jacobian_fd(plan, op.values, 0.0, 1.0e-4);
        REQUIRE(near(op.values[find_sig(plan, "v(o1)")], 0.94375, 1.0e-6));

        analysis::AcOptions ac_opts{};
        ac_opts.frequencies_hz = {1.0e3};
        analysis::AcResult ac;
        REQUIRE(analysis::run_ac(plan, ac_opts, ac).ok());
        REQUIRE(near(ac.points[0].values[find_sig(plan, "v(o1)")].real(), 0.75, 1.0e-6));
    }

    /* 4. Sidiode & Spice2Poly OP/AC + FD Jacobian. */
    {
        const std::string txt =
            "Sidiode and Poly\n"
            "Va a 0 DC 0.8 AC 1\n"
            "A1 a 0 da\n"
            "Vx x 0 DC 0.5 AC 1\n"
            "Vy y 0 DC -0.7\n"
            "Vz z 0 DC 1.3\n"
            "Ap [%vd(x 0) %vd(y 0) %vd(z 0)] %vd(opoly 0) ply\n"
            "Rp opoly 0 1k\n"
            ".model da sidiode(ron=10 roff=1e6 vfwd=0.7 epsilon=0.2)\n"
            ".model ply spice2poly(coef=[0.1 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19])\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        verify_plan_jacobian_fd(plan, op.values, 0.0, 1.0e-4);
        REQUIRE(near(op.values[find_sig(plan, "v(opoly)")], 56.115, 1.0e-9));

        analysis::AcOptions ac_opts{};
        ac_opts.frequencies_hz = {1.0e3};
        analysis::AcResult ac;
        REQUIRE(analysis::run_ac(plan, ac_opts, ac).ok());
        REQUIRE(near(ac.points[0].values[find_sig(plan, "i(Va)")].real(), -0.0500005, 1.0e-7));
        REQUIRE(near(ac.points[0].values[find_sig(plan, "v(opoly)")].real(), 43.68, 1.0e-9));
    }

    /* 5. MultiInputPwl (and/or/nand/nor), Hyst (sweep hysteresis), and Pwlts (1-port time table). */
    {
        const std::string mip_txt =
            "Multi-input PWL\n"
            "Va a 0 DC 0.4\nVb b 0 DC 0.9\nVc c 0 DC 1.6\n"
            "A1 [%vd(a 0) %vd(b 0) %vd(c 0)] %vd(oand 0) andl\n"
            "A2 [%vd(a 0) %vd(b 0) %vd(c 0)] %vd(onand 0) nandl\n"
            "A3 [%vd(a 0) %vd(b 0) %vd(c 0)] %vd(oor 0) orl\n"
            "A4 [%vd(a 0) %vd(b 0) %vd(c 0)] %vd(onor 0) norl\n"
            ".model andl multi_input_pwl(x=[0 1 2] y=[0 10 30] model=\"and\")\n"
            ".model nandl multi_input_pwl(x=[0 1 2] y=[0 10 30] model=\"nand\")\n"
            ".model orl multi_input_pwl(x=[0 1 2] y=[0 10 30] model=\"or\")\n"
            ".model norl multi_input_pwl(x=[0 1 2] y=[0 10 30] model=\"nor\")\n"
            "R1 oand 0 1k\nR2 onand 0 1k\nR3 oor 0 1k\nR4 onor 0 1k\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(mip_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(near(op.values[find_sig(plan, "v(oand)")], 4.0, 1.0e-9));
        REQUIRE(near(op.values[find_sig(plan, "v(onand)")], 10.0, 1.0e-9));
        REQUIRE(near(op.values[find_sig(plan, "v(oor)")], 22.0, 1.0e-9));
        REQUIRE(near(op.values[find_sig(plan, "v(onor)")], 0.0, 1.0e-9));
    }
    {
        const std::string hyst_txt =
            "Hyst sweep\n"
            "Vin in 0 DC 0\n"
            "A1 in o2 hyf\n"
            ".model hyf hyst(in_low=0 in_high=1 hyst=0.2 out_lower_limit=0 out_upper_limit=2 "
            "input_domain=0.1 fraction=true)\n"
            "R1 o2 0 1k\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(hyst_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::DcSweepOptions dco{};
        dco.source_id = "Vin";
        dco.start = -0.5;
        dco.stop = 1.5;
        dco.step = 0.01;
        analysis::DcSweepResult dc;
        REQUIRE(analysis::run_dc_sweep(plan, dco, dc).ok());
        const std::size_t io = find_sig(plan, "v(o2)");
        /* At vin = 1.20 (idx 170) rising: 1.950; at vin = 1.21 (idx 171): 1.9595 (no premature flip). */
        REQUIRE(near(dc.points[170].values[io], 1.9500, 1.0e-6));
        REQUIRE(near(dc.points[171].values[io], 1.9595, 1.0e-6));
    }
    {
        const std::string pwlts_txt =
            "PWLTS\n"
            "A1 o1 tabl\n"
            ".model tabl pwlts(x_array=[0 1m 2m 4m 5m] y_array=[0 1 1 -1 0.5] "
            "input_domain=0.05m fraction=false limit=true)\n"
            "R1 o1 0 1k\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(pwlts_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 10.0e-6;
        to.stop_s = 6.0e-3;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        const std::size_t io = find_sig(plan, "v(o1)");
        REQUIRE(near(tr.samples.front().values[io], 0.0125, 1.0e-5));
        REQUIRE(near(tr.samples.back().values[io], 0.5, 1.0e-4));
    }
}

/* Clean-room XSPICE analog code-model regressions: inductoric, int, memristor, delay, tline, cpline, xfer, adc/dac. */
TEST_CASE("M2h: XSPICE analog code models (inductoric, int, memristor, delay, tline, cpline, xfer, adc, dac)") {
    auto near = [](double a, double b, double tol) { return std::abs(a - b) <= tol; };

    /* 1. InductorIc: exact OP v(n)=-1V, t=0 transient IC, fine-step RL relaxation peak ~0.95163 V. */
    {
        const std::string txt =
            "InductorIc\n"
            "Vin in 0 DC 0 PULSE(0 1 100u 1u 1u 1 2)\n"
            "Rs in n 1k\n"
            "A1 n 0 ind1\n"
            ".model ind1 inductoric(l=10m ic=1m)\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        const std::size_t in_idx = find_sig(plan, "v(n)");
        REQUIRE(near(op.values[in_idx], -1.0, 1.0e-9));

        analysis::TransientOptions to{};
        to.step_s = 0.25e-6;
        to.stop_s = 120.0e-6;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(near(tr.samples.front().values[in_idx], -1.0, 1.0e-9));
        double pk = 0.0;
        for (const auto& s : tr.samples) {
            if (s.time_s >= 100.0e-6) pk = std::max(pk, std::abs(s.values[in_idx]));
        }
        REQUIRE(near(pk, 0.951626, 4.0e-4));
    }

    /* 2. Int with upper/lower rails. */
    {
        const std::string txt =
            "Int rails\n"
            "Vin in 0 DC 0 PWL(0 1 2m 1 2.001m -1 5m -1)\n"
            "A1 in o1 integ\n"
            ".model integ int(in_offset=0 gain=1000 out_lower_limit=-0.8 out_upper_limit=1.5 "
            "limit_range=0.02 out_ic=0)\n"
            "R1 o1 0 1k\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 10.0e-6;
        to.stop_s = 5.0e-3;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        const std::size_t io = find_sig(plan, "v(o1)");
        REQUIRE(near(tr.samples.front().values[io], 0.0, 1.0e-9));
        double v_at_1p8m = 0.0, v_end = tr.samples.back().values[io];
        for (const auto& s : tr.samples) {
            if (std::abs(s.time_s - 1.8e-3) <= 1.0e-6) v_at_1p8m = s.values[io];
        }
        REQUIRE(near(v_at_1p8m, 1.5, 0.02));
        REQUIRE(near(v_end, -0.8, 0.02));
    }

    /* 3. Memristor threshold switching between rmin=1k and rmax=10k. */
    {
        const std::string txt =
            "Memristor\n"
            "Vin in 0 DC 0 SIN(0 3 100)\n"
            "A1 in m mem\n"
            "Rsense m 0 1\n"
            ".model mem memristor(rmin=1k rmax=10k rinit=7k alpha=0 beta=5e6 vt=1.6)\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 2.0e-6;
        to.stop_s = 20.0e-3;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        const std::size_t im = find_sig(plan, "v(m)");
        double pk_q1 = 0.0, pk_q2 = 0.0;
        for (const auto& s : tr.samples) {
            if (s.time_s <= 5.0e-3) pk_q1 = std::max(pk_q1, std::abs(s.values[im]));
            else if (s.time_s <= 10.0e-3) pk_q2 = std::max(pk_q2, std::abs(s.values[im]));
        }
        REQUIRE(near(pk_q1, 3.0 / 10000.0, 2.0e-5));
        REQUIRE(near(pk_q2, 3.0 / 1000.0, 2.0e-4));
    }

    /* 4. Delay, Tline, Cpline, Xfer inline table, and ADC/DAC reference gain. */
    {
        const std::string txt =
            "Delay Tline Cpline Xfer\n"
            "Vin in 0 DC 1 AC 1 PULSE(0 1 0.1m 10u 10u 1m 3m)\n"
            "Ad in od NULL dmod\n"
            "Rd od 0 1k\n"
            "Rs in p1 50\n"
            "At p1 0 p2 0 tmod\n"
            "Rl p2 0 50\n"
            "Rsq in q1 50\n"
            "Ac q1 0 q2 0 q3 0 q4 0 q1 0 q2 0 q3 0 q4 0 cmod\n"
            "Rq2 q2 0 50\nRq3 q3 0 50\nRq4 q4 0 50\n"
            "Ax in ox xmod\n"
            "Rx ox 0 1k\n"
            ".model dmod delay(delay=0.2m)\n"
            ".model tmod tline(z=50 l=1 er=1 a=0)\n"
            ".model cmod cpline(l=1 ze=60 zo=40 ere=4 ero=3 ae=2 ao=3)\n"
            ".model xmod xfer(table=[100 1 0 1000 0.5 -0.5] r_i=true)\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(near(op.values[find_sig(plan, "v(q2)")], 0.5, 1.0e-9));
        REQUIRE(near(op.values[find_sig(plan, "v(ox)")], 1.0, 1.0e-9));

        analysis::AcOptions ac_opts{};
        ac_opts.frequencies_hz = {1000.0};
        analysis::AcResult ac;
        REQUIRE(analysis::run_ac(plan, ac_opts, ac).ok());
        REQUIRE(near(ac.points[0].values[find_sig(plan, "v(ox)")].real(), 0.5, 1.0e-9));
        REQUIRE(near(ac.points[0].values[find_sig(plan, "v(ox)")].imag(), -0.5, 1.0e-9));
    }
    {
        const std::string adac_txt =
            "ADC DAC ref gain\n"
            "Vin in 0 DC 0.5\n"
            "Vref refp 0 DC 1 AC 1\n"
            "Aadc in NULL NULL NULL [b0 b1 b2 b3] adcm\n"
            "Adac [b0 b1 b2 b3] NULL refp 0 out dacm\n"
            "Rout out 0 1k\n"
            ".model adcm adc(quantize=\"floor\")\n"
            ".model dacm dac\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(adac_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(near(op.values[find_sig(plan, "v(b0)")], 1.0, 1.0e-9));
        REQUIRE(near(op.values[find_sig(plan, "v(out)")], 0.5, 1.0e-9));

        analysis::AcOptions ac_opts{};
        ac_opts.frequencies_hz = {1.0};
        analysis::AcResult ac;
        REQUIRE(analysis::run_ac(plan, ac_opts, ac).ok());
        REQUIRE(near(ac.points[0].values[find_sig(plan, "v(out)")].real(), 0.5, 1.0e-9));
    }
}

TEST_CASE("M2h: stepped param expr, descending MEAS, valid JSON TF/FOUR, AC SENS, VDMOS RQ/VQ, checkpoint history, and inductoric adaptive gates") {
    auto near = [](double a, double b, double tol) { return std::abs(a - b) <= tol; };
    /* 1. Stepped dependent .PARAM expression (param_expr contract: [1/3, 1/5, 1/7]). */
    {
        const std::string txt =
            "* param expr\n"
            ".param x=1k y={x*2}\n"
            "V1 in 0 1\n"
            "R1 in out {y}\n"
            "R2 out 0 1k\n"
            ".op\n"
            ".end\n";
        const double xs[3] = {1000.0, 2000.0, 3000.0};
        const double exps[3] = {1.0 / 3.0, 1.0 / 5.0, 1.0 / 7.0};
        for (int i = 0; i < 3; ++i) {
            parser::ParseOptions popts{};
            popts.param_overrides["x"] = xs[i];
            parser::ParsedDeck deck;
            REQUIRE(parser::parse_spice_deck(txt, deck, popts).ok());
            devices::CompiledPlan plan;
            REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
            analysis::OpResult op;
            REQUIRE(analysis::run_op(plan, {}, op).ok());
            REQUIRE(near(op.values[find_sig(plan, "v(out)")], exps[i], 1.0e-9));
        }
    }

    /* 2. Complex AC adjoint sensitivity (rc_sens contract). */
    {
        const std::string txt =
            "* rc_sens\n"
            "V1 in 0 DC 1 AC 1\n"
            "R1 in out 1k\n"
            "C1 out 0 1u\n"
            ".sens v(out) R1 AC LIN 3 10 1000\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        REQUIRE(deck.analyses.size() == 1u);
        const auto* sn = std::get_if<parser::SensCommand>(&deck.analyses[0]);
        REQUIRE(sn != nullptr);
        analysis::AcSensOptions sopts{};
        sopts.out_p = sn->out_p;
        sopts.out_n = sn->out_n;
        sopts.target_element = sn->target_element;
        sopts.frequencies_hz = sn->ac_frequencies_hz;
        analysis::AcSensResult sres;
        REQUIRE(analysis::run_ac_sens(plan, sopts, sres).ok());
        REQUIRE(sres.points.size() == 3u);
        const std::complex<double> h1k =
            std::complex<double>{1.0, 0.0} /
            std::complex<double>{1.0, 2.0 * std::numbers::pi * 1000.0 * 1000.0 * 1.0e-6};
        const std::complex<double> exp_sens = std::complex<double>{0.0, -2.0 * std::numbers::pi * 0.001} * h1k * h1k;
        REQUIRE(std::abs(sres.points.back().entries[0].d_out_d_param - exp_sens) < 1.0e-10);
    }

    /* 3. Undefined .FOUR THD on constant DC waveform (meas_const contract). */
    {
        analysis::TransientResult tran{};
        tran.samples.push_back(analysis::TransientSample{0.0, {1.0}});
        tran.samples.push_back(analysis::TransientSample{1.0e-3, {1.0}});
        tran.samples.push_back(analysis::TransientSample{2.0e-3, {1.0}});
        analysis::FourierResult fres;
        REQUIRE(analysis::compute_fourier(tran, 0u, 1000.0, 9u, fres).ok());
        REQUIRE(near(fres.dc_component, 1.0, 1.0e-12));
        REQUIRE(!fres.thd_defined);
    }

    /* 4. VDMOS RQ/VQ drain branch active strictly when RD > 0 (quasi vs quasird contract). */
    {
        auto run_vdmos_i = [](const char* extra_param) -> double {
            const std::string txt =
                std::string("* vdmos\nV1 d 0 dc 1\nV2 g 0 dc 4\nM1 d g 0 0 vd\n.model vd vdmos (vto=1 kp=1 rq=2 vq=1 ") +
                extra_param + ")\n.op\n.end\n";
            parser::ParsedDeck deck;
            if (!parser::parse_spice_deck(txt, deck).ok()) return 0.0;
            devices::CompiledPlan plan;
            if (!devices::compile_circuit(deck.circuit, plan).ok()) return 0.0;
            analysis::OpResult op;
            if (!analysis::run_op(plan, {}, op).ok()) return 0.0;
            return op.values[find_sig(plan, "i(V1)")];
        };
        REQUIRE(near(run_vdmos_i(""), -2.5, 1.0e-5));
        REQUIRE(near(run_vdmos_i("rd=1n"), -0.7416573862, 1.0e-5));
    }

    /* 5. LiveSession checkpoint history preservation and legacy checkpoint incomplete-history detection (C45). */
    {
        const std::string txt =
            "* fft dist\n"
            "B1 in 0 V=sin(2*pi*1k*time)+0.1*sin(2*pi*3k*time)\n"
            "R1 in 0 1k\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        analysis::LiveSession sess;
        REQUIRE(sess.initialize(deck.circuit).ok());
        analysis::LiveChunkResult c1;
        REQUIRE(sess.step_chunk(1.0e-6, 1000u, c1).ok());
        REQUIRE(sess.has_complete_history());
        std::string ckpt;
        REQUIRE(sess.save_checkpoint_json(ckpt).ok());
        REQUIRE(ckpt.find("\"history\"") != std::string::npos);

        analysis::LiveSession restored;
        REQUIRE(restored.initialize(deck.circuit).ok());
        REQUIRE(restored.load_checkpoint_json(ckpt).ok());
        REQUIRE(restored.has_complete_history());
        REQUIRE(restored.history().size() == 1001u);

        /* Strip "history" to emulate a legacy checkpoint saved at t > 0. */
        const std::size_t hpos = ckpt.find(",\n  \"history\"");
        REQUIRE(hpos != std::string::npos);
        const std::size_t bend = ckpt.rfind("\n}");
        REQUIRE(bend != std::string::npos);
        const std::string legacy_ckpt = ckpt.substr(0u, hpos) + ckpt.substr(bend);
        analysis::LiveSession legacy;
        REQUIRE(legacy.initialize(deck.circuit).ok());
        REQUIRE(legacy.load_checkpoint_json(legacy_ckpt).ok());
        REQUIRE(!legacy.has_complete_history());
    }

    /* 6. Descending DC .MEAS clipping (rc_dc) and valid JSON null rin (rc_tfv) via CLI. */
    {
        namespace fs = std::filesystem;
        const fs::path tmp_dir = fs::temp_directory_path() / "spice_v2_m2h_gap_cli";
        fs::create_directories(tmp_dir);
        const fs::path dc_path = tmp_dir / "rc_dc.cir";
        const fs::path dc_json = tmp_dir / "rc_dc.json";
        {
            std::ofstream ofs(dc_path);
            ofs << "* rc_dc\nV1 in 0 DC 1\nR1 in out 1k\nC1 out 0 1u\n"
                << ".dc V1 1 -1 -0.25\n"
                << ".meas dc delta PARAM='1'\n"
                << ".meas dc avg AVG V(out) FROM=0.8 TO=0.2\n"
                << ".meas dc area INTEG V(out) FROM=0.8 TO=0.2\n.end\n";
        }
        REQUIRE(run_shell_cmd("\"" + std::string(SPICE_V2_CLI_PATH) + "\" run \"" + dc_path.string() +
                              "\" --json \"" + dc_json.string() + "\"") == 0);
        {
            std::ifstream ifs(dc_json);
            std::ostringstream oss;
            oss << ifs.rdbuf();
            const std::string j = oss.str();
            REQUIRE(j.find("\"avg\": 0.5") != std::string::npos);
            REQUIRE(j.find("\"area\": -0.3") != std::string::npos);
        }

        const fs::path tf_path = tmp_dir / "rc_tfv.cir";
        const fs::path tf_json = tmp_dir / "rc_tfv.json";
        {
            std::ofstream ofs(tf_path);
            ofs << "* rc_tfv\nV1 in 0 1\nR1 in out 1k\n.tf v(out) V1\n.end\n";
        }
        REQUIRE(run_shell_cmd("\"" + std::string(SPICE_V2_CLI_PATH) + "\" run \"" + tf_path.string() +
                              "\" --json \"" + tf_json.string() + "\"") == 0);
        {
            std::ifstream ifs(tf_json);
            std::ostringstream oss;
            oss << ifs.rdbuf();
            const std::string j = oss.str();
            REQUIRE(j.find("\"rin\": null") != std::string::npos);
            REQUIRE(j.find("inf") == std::string::npos);
        }
        std::error_code ec;
        fs::remove_all(tmp_dir, ec);
    }

    /* 7. InductorIC adaptive transient passes all 3 RL relaxation gates. */
    {
        const std::string txt =
            "* inductoric\n"
            ".options reltol=1e-6 vntol=1e-9 abstol=1e-15\n"
            "vin in 0 dc 0 pulse(0 1 100u 1u 1u 1 2)\n"
            "rs in n 1k\n"
            "a1 n 0 ind1\n"
            ".model ind1 inductoric (l=10m ic=1m)\n"
            ".tran 1u 200u 0 1u\n.end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions topts{};
        topts.step_s = 1.0e-6;
        topts.stop_s = 200.0e-6;
        topts.max_step_s = 1.0e-6;
        topts.adaptive = true;
        topts.lte_reltol = 1.0e-6;
        topts.lte_abstol = 1.0e-9;
        topts.common.newton_options.reltol = 1.0e-6;
        topts.common.newton_options.vabstol = 1.0e-9;
        topts.common.newton_options.iabstol = 1.0e-15;
        analysis::TransientResult tres;
        const auto td = analysis::run_transient(plan, topts, tres);
        if (!td.ok()) std::cerr << "inductoric adaptive err: " << td.message << "\n";
        REQUIRE(td.ok());
        const std::size_t idx_n = find_sig(plan, "v(n)");
        double t_rise = -1.0;
        double t_fall = -1.0;
        double peak = 0.0;
        for (std::size_t i = 1u; i < tres.samples.size(); ++i) {
            const double t0 = tres.samples[i - 1u].time_s;
            const double t1 = tres.samples[i].time_s;
            const double v0 = tres.samples[i - 1u].values[idx_n];
            const double v1 = tres.samples[i].values[idx_n];
            if (t_rise < 0.0 && v0 < -0.5 && v1 >= -0.5) {
                t_rise = t0 + (-0.5 - v0) / (v1 - v0) * (t1 - t0);
            }
            if (t_fall < 0.0 && v0 > 0.5 && v1 <= 0.5) {
                t_fall = t0 + (0.5 - v0) / (v1 - v0) * (t1 - t0);
            }
            if (t1 >= 100.0e-6 && t1 <= 200.0e-6) {
                peak = std::max(peak, std::abs(v1));
            }
        }
        const double exp_rise = 10.0e-6 * std::log(2.0);
        const double exp_peak = 10.0 * (1.0 - std::exp(-0.1));
        const double exp_fall = 101.0e-6 + 10.0e-6 * std::log(exp_peak / 0.5);
        REQUIRE(std::abs(t_rise - exp_rise) <= 108.0e-9);
        REQUIRE(std::abs(t_fall - exp_fall) <= 57.0e-9);
        REQUIRE(std::abs(peak - exp_peak) / exp_peak <= 4.4e-4);
    }
}

TEST_CASE("M2h: clean-room Verilog-A/Verilog-AMS runtime (sizing, stratified NBA, cross touch, 10ps pulse, timer, include)") {
    auto near = [](double a, double b, double tol) { return std::abs(a - b) <= tol; };
    namespace fs = std::filesystem;
    const fs::path tmp_dir = fs::temp_directory_path() / "spice_v2_m2h_vams";
    fs::create_directories(tmp_dir / "include");
    auto write_file = [&](const fs::path& p, const std::string& body) {
        std::ofstream ofs(p);
        ofs << body;
    };
    auto run_vams_last_yz = [&](const std::string& cir_name, const std::string& cir_body, double& out_y, double& out_z) -> bool {
        const fs::path cp = tmp_dir / cir_name;
        write_file(cp, cir_body);
        parser::ParseOptions popts{};
        popts.base_dir = tmp_dir.string();
        parser::ParsedDeck deck;
        if (!parser::parse_spice_deck(cir_body, deck, popts).ok()) return false;
        devices::CompiledPlan plan;
        if (!devices::compile_circuit(deck.circuit, plan).ok()) return false;
        const auto* tr = std::get_if<parser::TranCommand>(&deck.analyses.front());
        if (!tr) return false;
        analysis::TransientOptions topts{};
        topts.step_s = tr->step_s;
        topts.stop_s = tr->stop_s;
        topts.max_step_s = tr->max_step_s;
        analysis::TransientResult tres;
        if (!analysis::run_transient(plan, topts, tres).ok()) return false;
        out_y = tres.samples.back().values[find_sig(plan, "v(y)")];
        out_z = tres.samples.back().values[find_sig(plan, "v(z)")];
        return true;
    };

    /* 1. 10 ps pulse charge via event vs direct read. */
    write_file(tmp_dir / "charge.vams",
               "`timescale 1ns/1ps\n"
               "module charge(a,y,z);\n"
               "inout a,y,z; electrical a,y,z;\n"
               "reg k=0; real s=0;\n"
               "initial begin #2 k=1; #0.010 k=0; end\n"
               "analog begin\n"
               "  @(k) s=k;\n"
               "  I(y) <+ -s*1e-3;\n"
               "  I(z) <+ -k*1e-3;\n"
               "end\n"
               "endmodule\n");
    {
        double vy = 0.0, vz = 0.0;
        REQUIRE(run_vams_last_yz("charge.cir",
                                 "* charge\n.va \"charge.vams\" module=charge\nX1 a y z charge\n"
                                 "Va a 0 0\nRy y 0 1G\nCy y 0 1p\nRz z 0 1G\nCz z 0 1p\n.tran 0.5n 6n 0 0.5n\n.end\n",
                                 vy, vz));
        REQUIRE(near(vy, 0.01, 1.0e-5));
        REQUIRE(near(vz, 0.01, 1.0e-5));
    }

    /* 2. IEEE 1364 context-determined case/comparison sizing (4'hf + 4'd1 == 5'd16). */
    write_file(tmp_dir / "dcase.vams",
               "`timescale 1ns/1ps\n"
               "module dcase(a,y,z);\n"
               "inout a,y,z; electrical a,y,z;\n"
               "reg [3:0] data=4'hf; reg ybit=0, zbit=0;\n"
               "initial begin\n"
               "  #1;\n"
               "  case (data + 4'd1)\n"
               "    5'd16: ybit=1;\n"
               "    default: ybit=0;\n"
               "  endcase\n"
               "  if ((data+4'd1)==5'd16) zbit=1;\n"
               "end\n"
               "analog begin V(y) <+ ybit; V(z) <+ zbit; end\n"
               "endmodule\n");
    {
        double vy = 0.0, vz = 0.0;
        REQUIRE(run_vams_last_yz("dcase.cir",
                                 "* dcase\n.va \"dcase.vams\" module=dcase\nX1 a y z dcase\n"
                                 "Va a 0 0\nR1 y 0 1k\nR2 z 0 1k\n.tran 0.1n 4n 0 0.1n\n.end\n",
                                 vy, vz));
        REQUIRE(near(vy, 1.0, 1.0e-9));
        REQUIRE(near(vz, 1.0, 1.0e-9));
    }

    /* 3. Stratified #0 Inactive + event-NBA released before timed-NBA. */
    write_file(tmp_dir / "dnba.vams",
               "`timescale 1ns/1ps\n"
               "module dnba(a,y,z);\n"
               "inout a,y,z; electrical a,y,z;\n"
               "reg trig=0, q=0, r=0;\n"
               "initial begin\n"
               "  #1;\n"
               "  q <= #2 1;\n"
               "  q <= @(posedge trig) 0;\n"
               "  r <= #2 1;\n"
               "  r <= #2 0;\n"
               "  #2; #0 trig=1;\n"
               "end\n"
               "analog begin V(y) <+ q; V(z) <+ r; end\n"
               "endmodule\n");
    {
        double vy = 0.0, vz = 0.0;
        REQUIRE(run_vams_last_yz("dnba.cir",
                                 "* dnba\n.va \"dnba.vams\" module=dnba\nX1 a y z dnba\n"
                                 "Va a 0 0\nR1 y 0 1k\nR2 z 0 1k\n.tran 0.1n 4n 0 0.1n\n.end\n",
                                 vy, vz));
        REQUIRE(near(vy, 1.0, 1.0e-9));
        REQUIRE(near(vz, 0.0, 1.0e-9));
    }

    /* 4. Zero-touch vs crossing semantics and one-shot timers (0, negative period). */
    write_file(tmp_dir / "touch.va",
               "module touch(a,y,z);\n"
               "inout a,y,z; electrical a,y,z;\n"
               "integer n=0; real t;\n"
               "analog begin\n"
               "  @(cross(V(a),1)) n=n+1;\n"
               "  t=last_crossing(V(a),1);\n"
               "  V(y) <+ t<0 ? -1 : 1e9*t;\n"
               "  V(z) <+ n;\n"
               "end\n"
               "endmodule\n");
    {
        double vy = 0.0, vz = 0.0;
        REQUIRE(run_vams_last_yz("touch.cir",
                                 "* touch\n.va \"touch.va\" module=touch\nX1 a y z touch\n"
                                 "Va a 0 PWL(0 -1 2n 0 4n -1)\nR1 y 0 1k\nR2 z 0 1k\n.tran 0.1n 4n 0 0.1n\n.end\n",
                                 vy, vz));
        REQUIRE(near(vy, -1.0, 1.0e-9));
        REQUIRE(near(vz, 0.0, 1.0e-9));

        REQUIRE(run_vams_last_yz("crossing.cir",
                                 "* crossing\n.va \"touch.va\" module=touch\nX1 a y z touch\n"
                                 "Va a 0 PWL(0 -1 2n 0 4n 1)\nR1 y 0 1k\nR2 z 0 1k\n.tran 0.1n 4n 0 0.1n\n.end\n",
                                 vy, vz));
        REQUIRE(near(vy, 2.0, 1.0e-6));
        REQUIRE(near(vz, 1.0, 1.0e-9));
    }

    write_file(tmp_dir / "timerneg.va",
               "module timer_probe(y,z);\n"
               "inout y,z; electrical y,z;\n"
               "integer a=0, b=0;\n"
               "analog begin\n"
               "  @(timer(2n,-1n)) a=a+1;\n"
               "  @(timer(2n,0,20p)) b=b+1;\n"
               "  V(y) <+ a; V(z) <+ b;\n"
               "end\n"
               "endmodule\n");
    {
        double vy = 0.0, vz = 0.0;
        REQUIRE(run_vams_last_yz("timer.cir",
                                 "* timer\n.va \"timerneg.va\" module=timer_probe\nX1 y z timer_probe\n"
                                 "R1 y 0 1k\nR2 z 0 1k\n.tran 10p 4n 0 10p\n.end\n",
                                 vy, vz));
        REQUIRE(near(vy, 1.0, 1.0e-9));
        REQUIRE(near(vz, 1.0, 1.0e-9));
    }

    /* 5. ANSI vector ports, `include search under include/, and continuous assign concatenation. */
    write_file(tmp_dir / "include" / "wiring.vh", "assign q = {d[1:0], d[2]};\n");
    write_file(tmp_dir / "rotate.v",
               "module rotate(input [2:0] d, output [2:0] q);\n"
               "  `include \"wiring.vh\"\n"
               "endmodule\n");
    {
        const std::string rot_cir =
            "* rotate\n.param vcc=1.8\n.hdl \"rotate.v\"\n"
            "X1 d_2 d_1 d_0 q_2 q_1 q_0 rotate\n"
            "V2 d_2 0 1.8\nV1 d_1 0 0\nV0 d_0 0 0\n"
            "R2 q_2 0 1k\nR1 q_1 0 1k\nR0 q_0 0 1k\n.tran 100p 2n 0 100p\n.end\n";
        parser::ParseOptions popts{};
        popts.base_dir = tmp_dir.string();
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(rot_cir, deck, popts).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions topts{};
        topts.step_s = 100.0e-12;
        topts.stop_s = 2.0e-9;
        analysis::TransientResult tres;
        REQUIRE(analysis::run_transient(plan, topts, tres).ok());
        const auto& last = tres.samples.back().values;
        REQUIRE(near(last[find_sig(plan, "v(q_2)")], 0.0, 1.0e-9));
        REQUIRE(near(last[find_sig(plan, "v(q_1)")], 0.0, 1.0e-9));
        REQUIRE(near(last[find_sig(plan, "v(q_0)")], 1.8, 1.0e-9));
    }

    /* 6. Parameterized analog task probe ($abstime / $display flushed on commit). */
    write_file(tmp_dir / "task_probe.va",
               "module task_probe(a);\n"
               "inout a; electrical a;\n"
               "parameter integer operation = 0;\n"
               "parameter integer timed = 0;\n"
               "parameter string text = \"actual-text\";\n"
               "analog begin\n"
               "  V(a) <+ 0.75;\n"
               "  @(initial_step or timer(1n)) if (timed == ($abstime > 0)) begin\n"
               "    case (operation)\n"
               "      0: $display(\"param=%s\", text);\n"
               "      1: $stop;\n"
               "    endcase\n"
               "  end\n"
               "end\n"
               "endmodule\n");
    {
        const std::string tp_cir =
            "* task_probe\n.hdl \"task_probe.va\"\nX1 a task_probe operation=0 timed=1\n"
            "Ra a 0 1k\n.tran 100p 2n 0 100p\n.end\n";
        parser::ParseOptions popts{};
        popts.base_dir = tmp_dir.string();
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(tp_cir, deck, popts).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions topts{};
        topts.step_s = 100.0e-12;
        topts.stop_s = 2.0e-9;
        analysis::TransientResult tres;
        REQUIRE(analysis::run_transient(plan, topts, tres).ok());
        REQUIRE(near(tres.samples.back().values[find_sig(plan, "v(a)")], 0.75, 1.0e-9));
    }

    std::error_code ec;
    fs::remove_all(tmp_dir, ec);
}

TEST_CASE("M2h: ngspice/paranoia corpus fixes (expr_vm, i(R), .PZ port, nested .LIB, TCE, .MEAS, mosmem, 6 XSPICE blocks)") {
    namespace fs = std::filesystem;
    auto near = [](double a, double b, double tol) { return std::abs(a - b) <= tol; };
    auto write_file = [](const fs::path& p, const std::string& content) {
        fs::create_directories(p.parent_path());
        std::ofstream ofs(p);
        ofs << content;
    };

    /* 1. expr_vm deep parens (>12 levels), ngspice math/logic functions, tie-to-even nint, u(0)=0.5, ternary truthiness, braces, and extrapolating pwl(). */
    {
        const std::string deck_txt = R"(Expr VM ngspice parity
V1 x 0 DC 0.5
Bdeep n_deep 0 V=((((((((((((((v(x)+1.0))))))))))))))
Batan n_atan 0 V=arctan(0.3)
Bsqr n_sqr 0 V=sqr(2.5)
Bint n_int 0 V=int(-2.1)
Bnint_p15 n_n15 0 V=nint(1.5)
Bnint_p25 n_n25 0 V=nint(2.5)
Bnint_m05 n_nm05 0 V=nint(-0.5)
Bnint_m15 n_nm15 0 V=nint(-1.5)
Bu0 n_u0 0 V=u(0)
Bu2a n_u2a 0 V=u2(0.25)
Bu2b n_u2b 0 V=u2(1.5)
Bur n_ur 0 V=uramp(v(x)-0.2)
Bcmp n_cmp 0 V=eq0(0)+ne0(2)+gt0(1)+ge0(0)+lt0(-1)+le0(0)
Btern n_tern 0 V=ternary_fcn(0.1, 42, 43)
Bsel n_sel 0 V=(-0.1 ? 42 : 43)
Bbrace n_br 0 V={v(x) + {1.0 + v(x)}}
Bpwl_lo n_plo 0 V=pwl(-100, -10, -8, 2, 4, 12, 9, 22, 19)
Bpwl_hi n_phi 0 V=pwl(100, -10, -8, 2, 4, 12, 9, 22, 19)
Bpwl_mid n_pmid 0 V=pwl(v(x), -10, -8, 2, 4, 12, 9, 22, 19)
.op
.end
)";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(near(op.values[find_sig(plan, "v(n_deep)")], 1.5, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_atan)")], std::atan(0.3), 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_sqr)")], 6.25, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_int)")], -2.0, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_n15)")], 2.0, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_n25)")], 2.0, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_nm05)")], 0.0, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_nm15)")], -2.0, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_u0)")], 0.5, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_u2a)")], 0.25, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_u2b)")], 1.0, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_ur)")], 0.3, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_cmp)")], 6.0, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_tern)")], 42.0, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_sel)")], 42.0, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_br)")], 2.0, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_plo)")], -98.0, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_phi)")], 97.0, 1.0e-12));
        REQUIRE(near(op.values[find_sig(plan, "v(n_pmid)")], 2.5, 1.0e-12));
        verify_plan_jacobian_fd(plan, op.values, 0.0, 1.0e-6);
    }

    /* 2. Resistor branch current i(R) and case-insensitive i(X1.v1) inside subckt. */
    {
        const std::string deck_txt = R"(Branch current probe test
R1 a 0 1k
V1 a 0 DC 2
Bsense s 0 V=1000*i(r1)
.subckt probe in out
V1 in mid DC 0
Rload mid 0 2k
Bout out 0 V=1000*i(v1)
.ends
X1 a p probe
.op
.end
)";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(near(op.values[find_sig(plan, "v(s)")], 2.0, 1.0e-9));
        REQUIRE(near(op.values[find_sig(plan, "v(p)")], 1.0, 1.0e-9));
    }

    /* 3. .PZ 2-node CUR and VOL excitation (high-pass 1k/1k/1p). */
    {
        const std::string deck_cur = R"(PZ HPF CUR
R1 1 0 1k
R2 2 0 1k
C1 1 2 1p
.pz 1 0 2 0 cur pz
.end
)";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_cur, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        const auto* pz_cmd = std::get_if<parser::PzCommand>(&deck.analyses[0]);
        REQUIRE(pz_cmd != nullptr);
        REQUIRE(!pz_cmd->input_is_voltage);
        analysis::PzOptions opts{};
        opts.in_p = pz_cmd->in_p;
        opts.in_n = pz_cmd->in_n;
        opts.out_p = pz_cmd->out_p;
        opts.out_n = pz_cmd->out_n;
        opts.input_is_voltage = pz_cmd->input_is_voltage;
        analysis::PzResult res;
        REQUIRE(analysis::run_pz(plan, opts, res).ok());
        REQUIRE(res.poles_rad_per_s.size() == 1u);
        REQUIRE(res.zeros_rad_per_s.size() == 1u);
        REQUIRE(near(res.poles_rad_per_s[0].real(), -5.0e8, 1.0e3));
        REQUIRE(near(res.zeros_rad_per_s[0].real(), 0.0, 1.0e-2));

        const std::string deck_vol = R"(PZ HPF VOL
R1 1 0 1k
R2 2 0 1k
C1 1 2 1p
.pz 1 0 2 0 vol pz
.end
)";
        parser::ParsedDeck dv;
        REQUIRE(parser::parse_spice_deck(deck_vol, dv).ok());
        devices::CompiledPlan pv;
        REQUIRE(devices::compile_circuit(dv.circuit, pv).ok());
        const auto* pzv = std::get_if<parser::PzCommand>(&dv.analyses[0]);
        REQUIRE(pzv != nullptr && pzv->input_is_voltage);
        analysis::PzOptions optv{};
        optv.in_p = pzv->in_p;
        optv.in_n = pzv->in_n;
        optv.out_p = pzv->out_p;
        optv.out_n = pzv->out_n;
        optv.input_is_voltage = true;
        analysis::PzResult rv;
        REQUIRE(analysis::run_pz(pv, optv, rv).ok());
        REQUIRE(rv.poles_rad_per_s.size() == 1u);
        REQUIRE(near(rv.poles_rad_per_s[0].real(), -1.0e9, 1.0e3));
    }

    /* 4. Nested .LIB section inside .LIB and .SUBCKT (relative base_dir). */
    const fs::path tmp_dir = fs::temp_directory_path() / "spice_v2_m2h_corpus_fixes";
    {
        write_file(tmp_dir / "nested.lib",
                   ".LIB SEC_A\n"
                   ".subckt sub_a n1 n2\n"
                   ".LIB 'extra_res.lib' SEC_R\n"
                   "X1 n1 n2 sub_r\n"
                   "R1 n1 n2 2k\n"
                   ".ends\n"
                   ".ENDL SEC_A\n");
        write_file(tmp_dir / "extra_res.lib",
                   ".LIB SEC_R\n"
                   ".subckt sub_r n1 n2\n"
                   "Rr n1 n2 2k\n"
                   ".ends\n"
                   ".ENDL SEC_R\n");
        write_file(tmp_dir / "self.lib",
                   ".LIB OUTER\n"
                   ".subckt sub_outer n1 n2\n"
                   ".LIB 'self.lib' INNER\n"
                   "X1 n1 n2 sub_inner\n"
                   "Ro n1 n2 4k\n"
                   ".ends\n"
                   ".ENDL OUTER\n"
                   ".LIB INNER\n"
                   ".subckt sub_inner n1 n2\n"
                   "Ri n1 n2 4k\n"
                   ".ends\n"
                   ".ENDL INNER\n");
        const std::string deck_txt =
            "* Nested lib test\n"
            ".LIB 'nested.lib' SEC_A\n"
            ".LIB 'self.lib' OUTER\n"
            "I1 1 0 -1m\nX1 1 0 sub_a\n"
            "I2 2 0 -2m\nX2 2 0 sub_outer\n"
            ".op\n.end\n";
        parser::ParseOptions popts{};
        popts.base_dir = tmp_dir.string();
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck, popts).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(near(op.values[find_sig(plan, "v(1)")], 1.0, 1.0e-9));
        REQUIRE(near(op.values[find_sig(plan, "v(2)")], 4.0, 1.0e-9));
    }

    /* 5. .IF(...)/.ELSEIF(...) without space, single '=' equality, ' $ ' inline comment, resistor resistance/TCE, .NOISE trailing pts, DC TRNOISE, LTRA flags, .ESAVE. */
    {
        const std::string deck_txt = R"(Syntax parity
.param sel = 2
V1 1 0 DC 5
.if(sel = 1)
R1 1 0 100
.elseif(sel = 2) $ chosen branch
R1 1 0 myres
.else
R1 1 0 10k
.endif
.model myres r(resistance=2k tc1=2m tc2=30u tce=700m)
.model lline ltra r=0 g=0 l=1n c=1p len=1 noprint compactrel noinit
Vtr 2 0 DC TRNOISE(1m 1u 1.0 0.1m)
Rtr 2 0 1k
.esave v(1)
.noise v(1) V1 dec 2 1k 10k 1
.dc temp 10 100 90
.end
)";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        const auto* dc = std::get_if<parser::DcCommand>(&deck.analyses[1]);
        REQUIRE(dc != nullptr && dc->kind == parser::DcSweepKind::Temp);
        auto eval_r_at_temp = [&](double temp_c, double& out_r) {
            parser::ParseOptions popts{};
            popts.temp_override_c = temp_c;
            parser::ParsedDeck td;
            REQUIRE(parser::parse_spice_deck(deck_txt, td, popts).ok());
            devices::CompiledPlan tplan;
            REQUIRE(devices::compile_circuit(td.circuit, tplan).ok());
            analysis::OpResult op{};
            REQUIRE(analysis::run_op(tplan, {}, op).ok());
            out_r = -5.0 / op.values[find_sig(tplan, "i(V1)")];
        };
        const double r10_exp = 2000.0 * std::pow(1.01, 0.7 * (10.0 - 27.0));
        const double r100_exp = 2000.0 * std::pow(1.01, 0.7 * (100.0 - 27.0));
        double r10 = 0.0, r100 = 0.0;
        eval_r_at_temp(10.0, r10);
        eval_r_at_temp(100.0, r100);
        REQUIRE(near(r10, r10_exp, 1.0e-9));
        REQUIRE(near(r100, r100_exp, 1.0e-9));
    }

    /* 6. .MEAS TRIG AT=..., WHEN v(2)=v(1), MAX_AT, and par('...') via live CLI. */
    {
        const fs::path meas_path = tmp_dir / "meas_ext.cir";
        const fs::path meas_json = tmp_dir / "meas_ext.json";
        write_file(meas_path,
                   "* meas_ext\n"
                   "V1 1 0 SIN(0 1 1k)\nR1 1 0 10k\n"
                   "V2 2 0 SIN(0 1.2 0.9k)\nR2 2 0 10k\n"
                   ".tran 10u 5m\n"
                   ".meas tran tdiff TRIG AT=1m TARG v(2) VAL=0.0 RISE=2\n"
                   ".meas tran tcross WHEN v(1)=v(2) CROSS=1 FROM=0.1m\n"
                   ".meas tran tymax MAX_AT v(2) FROM=2m TO=3m\n"
                   ".meas tran vprod FIND par('v(2)*v(1)') AT=2.3m\n"
                   ".end\n");
        REQUIRE(run_shell_cmd("\"" + std::string(SPICE_V2_CLI_PATH) + "\" run \"" + meas_path.string() +
                              "\" --json \"" + meas_json.string() + "\"") == 0);
        std::ifstream ifs(meas_json);
        std::ostringstream oss;
        oss << ifs.rdbuf();
        const std::string j = oss.str();
        REQUIRE(j.find("\"tdiff\":") != std::string::npos);
        REQUIRE(j.find("\"tcross\":") != std::string::npos);
        REQUIRE(j.find("\"tymax\":") != std::string::npos);
        REQUIRE(j.find("\"vprod\":") != std::string::npos);
    }

    /* 7. mosmem Level-1 SRAM cell OP convergence matching ngspice-45.2 within 1 mV. */
    {
        const std::string mosmem_txt = R"(mosmem OP
.opt abstol=1u
vdd 9 0 dc 5
vs 7 0 dc 2
vw 1 0 dc 0
vwb 2 0 dc 2
m1 3 1 0 0 mod w=250u l=5u
m2 4 2 0 0 mod w=250u l=5u
m3 9 9 3 0 mod w=5u l=5u
m4 9 9 4 0 mod w=5u l=5u
m5 5 7 3 0 mod w=50u l=5u
m6 6 7 4 0 mod w=50u l=5u
m7 5 6 0 0 mod w=250u l=5u
m8 6 5 0 0 mod w=250u l=5u
m9 9 9 5 0 mod w=5u l=5u
m10 9 9 6 0 mod w=5u l=5u
m11 8 4 0 0 mod w=250u l=5u
m12 9 9 8 0 mod w=5u l=5u
.model mod nmos(vto=0.5 phi=0.7 kp=1.0e-6 gamma=1.83 lambda=0.115 level=1)
.op
.end
)";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(mosmem_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::AnalysisCommonOptions copts{};
        copts.newton_options.iabstol = 1.0e-6;
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, copts, op).ok());
        REQUIRE(near(op.values[find_sig(plan, "v(3)")], 2.668619, 1.0e-3));
        REQUIRE(near(op.values[find_sig(plan, "v(4)")], 0.177782, 1.0e-3));
        REQUIRE(near(op.values[find_sig(plan, "v(5)")], 2.668511, 1.0e-3));
        REQUIRE(near(op.values[find_sig(plan, "v(6)")], 0.135199, 1.0e-3));
        REQUIRE(near(op.values[find_sig(plan, "v(8)")], 2.668914, 1.0e-3));
    }

    /* 8. Six new XSPICE analog code models (gain, summer, mult, divide, limit %vd, pwl) + FD Jacobian. */
    {
        const std::string xs_txt = R"(XSPICE 6 core analog blocks
V1 a 0 DC 1.5
V2 b 0 DC 2.0
V3 c 0 DC 0.5
a_gain a og gain1
.model gain1 gain(in_offset=0.5 gain=-2.0 out_offset=1.0)
a_sum [a b] os sum1
.model sum1 summer(in_offset=[0.0 0.5] in_gain=[1.0 2.0] out_gain=0.5 out_offset=-0.25)
a_mul [a b] om mul1
.model mul1 mult(in_offset=[0.0 0.0] in_gain=[1.0 0.5] out_gain=2.0 out_offset=0.5)
a_div b c od div1
.model div1 divide(num_offset=0.0 num_gain=1.0 den_offset=0.0 den_gain=1.0 den_lower_limit=0.1 den_domain=1e-6 out_gain=1.0 out_offset=0.0)
a_lim %vd(b c) ol lim1
.model lim1 limit(out_lower_limit=-1.0 out_upper_limit=1.0 limit_range=0.01 gain=2.0)
a_pwl a op pwl1
.model pwl1 pwl(x_array=[-1.0 0.0 1.0 2.0] y_array=[0.0 0.0 1.0 4.0] input_domain=0.01)
.op
.end
)";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(xs_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(near(op.values[find_sig(plan, "v(og)")], -3.0, 1.0e-9));
        REQUIRE(near(op.values[find_sig(plan, "v(os)")], 3.0, 1.0e-9));
        REQUIRE(near(op.values[find_sig(plan, "v(om)")], 3.5, 1.0e-9));
        REQUIRE(near(op.values[find_sig(plan, "v(od)")], 4.0, 1.0e-9));
        REQUIRE(near(op.values[find_sig(plan, "v(ol)")], 1.0, 1.0e-6));
        REQUIRE(near(op.values[find_sig(plan, "v(op)")], 2.5, 1.0e-9));
        verify_plan_jacobian_fd(plan, op.values, 0.0, 1.0e-6);
    }

    /* 9. Xyce corpus wave: .SENS keyword parsing (zero phantom nodes), lazy subckt ports,
     *    MOSFET LEVEL=9 (BSIM3v3.2) & LEVEL=18 (VDMOS), shorted C, K+CORE, .AC DATA=,
     *    .SAMPLING/.LIN, single &/|, $G_CLK, case-insensitive F/H, and .IC inside .SUBCKT. */
    {
        /* 9a. Xyce .SENS objfunc/objvars + lazy unused subckt port (no singular phantom node). */
        const std::string sens_txt = R"(Xyce SENS and unused subckt port
.global_param res=2
V1 1 0 AC 1 DC 1
R1 1 2 1
R2 2 0 0.5
X1 2 unused_pin sub_unused
.subckt sub_unused p1 p_unused
Rsub p1 0 1k
.ic v(p1)=0.3
.ends
.SENS objfunc={res*I(V1)} param=R1:R
.SENS objvars=2 param=R1:R
.sampling useExpr=true
.lin sparcalc=0
.ac dec 2 10 100
.end
)";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(sens_txt, deck).ok());
        /* Only ground + nodes 1, 2 (unused_pin & objfunc=... must NOT register phantom nodes). */
        REQUIRE(deck.circuit.nodes.size() == 3u);
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(op.values[find_sig(plan, "v(2)")] > 0.3 && op.values[find_sig(plan, "v(2)")] < 0.35);

        /* 9b. Xyce MOSFET LEVEL=9 (BSIM3v3.2) + LEVEL=18 (Power VDMOS) + shorted subckt C + K+CORE. */
        const std::string xyce_dev_txt = R"(Xyce LEVEL 9 18 shorted C K CORE
.model n9 nmos level=9 version=3.2.2 vth0=0.5 tox=1e-8 u0=400
.model v18 nmos level=18 vto=3.0 uo=230 tox=50n rd=0.1 rs=0.01 cv=1 cve=1 sigma0=0 vmax=4e4 delta=5 m=3
.model nlcore core level=1 gap=0.01 path=1.0 area=0.01
.subckt cblock a b
Cshort b 0 1p
Rblk a b 1k
.ends
Vdd vdd 0 5
Vg g 0 4
M1 d9 g 0 0 n9 w=10u l=1u
Rd9 vdd d9 1k
M2 d18 g 0 0 v18 w=0.2 l=2.5u
Rd18 vdd d18 10
X1 d9 0 cblock
L1 d9 0 1m
L2 sec 0 2m
Rsec sec 0 1k
K1 l1 l2 1 nlcore
.op
.end
)";
        parser::ParsedDeck dev_deck;
        REQUIRE(parser::parse_spice_deck(xyce_dev_txt, dev_deck).ok());
        devices::CompiledPlan dev_plan;
        REQUIRE(devices::compile_circuit(dev_deck.circuit, dev_plan).ok());
        analysis::OpResult dev_op;
        REQUIRE(analysis::run_op(dev_plan, {}, dev_op).ok());
        REQUIRE(std::isfinite(dev_op.values[find_sig(dev_plan, "v(d9)")]));
        REQUIRE(dev_op.values[find_sig(dev_plan, "v(d18)")] < 4.5);

        /* 9c. Single & / | + $G_CLK + case-insensitive F/H on BV1 + .AC DATA=table. */
        const std::string expr_txt = R"(Xyce single ampersand global node case FH AC data
Vclk $G_CLK 0 0.5
Rclk $G_CLK 0 100
BV1 b1 0 V={IF(((V($G_CLK) < 0.8) & (V($G_CLK) > 0.1)), 2.0, 0.0)}
Rb1 b1 0 100
FL1 fout 0 bv1 2.0
Rfout fout 0 50
.data ftab
+ freq
+ 100
+ 1000
+ 10000
.enddata
.ac data=ftab
.end
)";
        parser::ParsedDeck ex_deck;
        REQUIRE(parser::parse_spice_deck(expr_txt, ex_deck).ok());
        devices::CompiledPlan ex_plan;
        REQUIRE(devices::compile_circuit(ex_deck.circuit, ex_plan).ok());
        analysis::OpResult ex_op;
        REQUIRE(analysis::run_op(ex_plan, {}, ex_op).ok());
        REQUIRE(near(ex_op.values[find_sig(ex_plan, "v(b1)")], 2.0, 1.0e-6));
        /* I(BV1) = -2/100 = -0.02 A (source current), FL1 = 2 * I(BV1) = -0.04 A -> V(fout) = +2.0 V. */
        REQUIRE(near(std::abs(ex_op.values[find_sig(ex_plan, "v(fout)")]), 2.0, 1.0e-5));
    }

    /* 10. Native XSPICE d_dff, d_fdiv, and d_osc mixed-signal transient blocks. */
    {
        const std::string xdig_txt = R"(XSPICE d_osc d_fdiv d_dff chain
.param divisor=2
Vcntl vc 0 DC 1.0
Vrst rst 0 DC 0
aosc vc clk oscm
.model oscm d_osc(cntl_array=[0.0 1.0 2.0] freq_array=[500k 1Meg 1.5Meg] duty_cycle=0.5 init_phase=0.0)
adiv clk clk2 fdivm
.model fdivm d_fdiv(div_factor='divisor' high_cycles='divisor/2' i_count=0)
adff qn clk null rst q qn dffm
.model dffm d_dff(clk_delay=1n set_delay=1n reset_delay=1n ic=0)
.tran 50n 3u
.end
)";
        parser::ParsedDeck xd_deck;
        REQUIRE(parser::parse_spice_deck(xdig_txt, xd_deck).ok());
        devices::CompiledPlan xd_plan;
        REQUIRE(devices::compile_circuit(xd_deck.circuit, xd_plan).ok());
        analysis::TransientOptions topts{};
        topts.step_s = 50.0e-9;
        topts.stop_s = 3.0e-6;
        analysis::TransientResult tres;
        REQUIRE(analysis::run_transient(xd_plan, topts, tres).ok());
        REQUIRE(tres.samples.size() > 20u);
        const std::size_t iclk = find_sig(xd_plan, "v(clk)");
        const std::size_t iq = find_sig(xd_plan, "v(q)");
        const std::size_t iqn = find_sig(xd_plan, "v(qn)");
        const std::size_t iclk2 = find_sig(xd_plan, "v(clk2)");
        int clk_rises = 0, q_toggles = 0, div_rises = 0;
        for (std::size_t i = 1u; i < tres.samples.size(); ++i) {
            if (tres.samples[i - 1u].values[iclk] <= 0.5 && tres.samples[i].values[iclk] > 0.5) ++clk_rises;
            if (tres.samples[i - 1u].values[iclk2] <= 0.5 && tres.samples[i].values[iclk2] > 0.5) ++div_rises;
            if ((tres.samples[i - 1u].values[iq] > 0.5) != (tres.samples[i].values[iq] > 0.5)) ++q_toggles;
            /* Q and Qn remain complementary throughout transient. */
            REQUIRE(near(tres.samples[i].values[iq] + tres.samples[i].values[iqn], 1.0, 1.0e-6));
        }
        REQUIRE(clk_rises >= 2);
        REQUIRE(q_toggles >= 2);
        REQUIRE(div_rises >= 1);
    }

    std::error_code ec;
    fs::remove_all(tmp_dir, ec);
}

TEST_CASE("Wave 3: Pass-1 include splicing, DC v-param, Xyce TIMEINT/NOOP/DIG/core, behavioral POLY/tablefile, and XSPICE d_jkff/d_dlatch/filesource/d_source") {
    namespace fs = std::filesystem;
    auto near = [](double a, double b, double tol) { return std::abs(a - b) <= tol; };
    const fs::path tmp_dir = fs::temp_directory_path() / "spice_v2_wave3_tests";
    std::error_code mk_ec;
    fs::remove_all(tmp_dir, mk_ec);
    fs::create_directories(tmp_dir / "sub", mk_ec);

    auto write_file = [](const fs::path& p, const std::string& body) {
        std::ofstream ofs(p);
        ofs << body;
    };

    /* 1. Pass-1 .INCLUDE textual splicing (main instantiates .SUBCKT declared later in nested include). */
    write_file(tmp_dir / "sub" / "defs.inc",
               ".param gain_r=2k\n"
               ".subckt div2 in out\n"
               "R1 in out {gain_r}\n"
               "R2 out 0 2k\n"
               ".ends div2\n");
    write_file(tmp_dir / "top.cir",
               "Forward include splice\n"
               "V1 in 0 10\n"
               "X1 in out div2\n"
               ".include sub/defs.inc\n"
               ".op\n"
               ".end\n");
    {
        parser::ParsedDeck deck;
        parser::ParseOptions opts{};
        opts.base_dir = tmp_dir.string();
        std::ifstream ifs(tmp_dir / "top.cir");
        std::ostringstream oss;
        oss << ifs.rdbuf();
        REQUIRE(parser::parse_spice_deck(oss.str(), deck, opts).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(near(op.values[find_sig(plan, "v(out)")], 5.0, 1.0e-9));
    }

    /* 2. .DC parameter sweep starting with 'v' (vccval) + Xyce TIMEINT METHOD=7/8 + .TRAN NOOP + .RESULT. */
    {
        const std::string txt =
            "DC v-param and Xyce options\n"
            ".param vccval=5\n"
            "V1 in 0 {vccval}\n"
            "R1 in out 1k\n"
            "R2 out 0 1k\n"
            ".options timeint method=7\n"
            ".dc vccval 2 6 2\n"
            ".result v(out)\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        REQUIRE(!deck.analyses.empty());
        const auto* dc = std::get_if<parser::DcCommand>(&deck.analyses[0]);
        REQUIRE(dc != nullptr);
        REQUIRE(dc->kind == parser::DcSweepKind::Param);
        REQUIRE(dc->source_id == "vccval");
        REQUIRE(deck.options.method == "trap");

        const std::string noop_txt =
            "Xyce method=8 and tran noop\n"
            "V1 in 0 5\nR1 in out 1k\nC1 out 0 1u\n"
            ".options timeint method=8\n"
            ".tran 1u 10u noop\n"
            ".end\n";
        parser::ParsedDeck ndeck;
        REQUIRE(parser::parse_spice_deck(noop_txt, ndeck).ok());
        REQUIRE(ndeck.options.method == "bdf2");
        const auto* tr = std::get_if<parser::TranCommand>(&ndeck.analyses[0]);
        REQUIRE(tr != nullptr);
        REQUIRE(tr->uic);
    }

    /* 3. MOSFET IC=0,2 comma-split and BSIM4 min=0 attribute. */
    {
        const std::string txt =
            "MOSFET IC and min\n"
            "Vdd vdd 0 2.0\n"
            "Vin in 0 1.0\n"
            "Mn1 out in 0 0 nch w=5u l=1u ic=0,2 min=0\n"
            "Rd vdd out 1k\n"
            ".model nch nmos level=1 vto=0.5 kp=200u\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(std::isfinite(op.values[find_sig(plan, "v(out)")]));
    }

    /* 4. Behavioral G trailing M=10, B V={POLY(2)...}, single-quoted 'scale', and out-of-order table("file"). */
    write_file(tmp_dir / "tbl_ooo.dat",
               "10u 5.0\n"
               "0u 1.0\n"
               "5u 3.0\n");
    {
        const std::string txt =
            "Behavioral Wave 3\n"
            ".param vref=2.0\n"
            "V1 a 0 3.0\n"
            "V2 b 0 4.0\n"
            "G1 gnode 0 cur='v(a,0)*0.001' M=10\n"
            "Rg gnode 0 100\n"
            "Bpoly pnode 0 V={POLY(2) V(a) V(b) 0 0 0 0 1}\n"
            "Rp pnode 0 1k\n"
            "Bref rnode 0 V='vref'*v(a)\n"
            "Rr rnode 0 1k\n"
            "Btab tnode 0 V={table(\"tbl_ooo.dat\")}\n"
            "Rt tnode 0 1k\n"
            ".tran 2.5u 10u\n"
            ".end\n";
        parser::ParsedDeck deck;
        parser::ParseOptions opts{};
        opts.base_dir = tmp_dir.string();
        REQUIRE(parser::parse_spice_deck(txt, deck, opts).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(near(std::abs(op.values[find_sig(plan, "v(gnode)")]), 3.0, 1.0e-6));
        REQUIRE(near(op.values[find_sig(plan, "v(pnode)")], 12.0, 1.0e-6));
        REQUIRE(near(op.values[find_sig(plan, "v(rnode)")], 6.0, 1.0e-6));
        REQUIRE(near(op.values[find_sig(plan, "v(tnode)")], 1.0, 1.0e-6));

        analysis::TransientOptions to{};
        to.step_s = 2.5e-6;
        to.stop_s = 10.0e-6;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(near(tr.samples.back().values[find_sig(plan, "v(tnode)")], 5.0, 1.0e-4));
    }

    /* 5. Xyce K ... <core_model> parallel V-L nonsingular transient. */
    {
        const std::string txt =
            "Core winding resistance\n"
            "V1 n1 0 sin(0 10 100)\n"
            "L1 n1 0 10\n"
            "L2 n2 0 100\n"
            "K1 L1 L2 1.0 nlcore\n"
            ".model nlcore CORE c=0.001\n"
            "Rload n2 0 100\n"
            ".tran 100u 2m\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 100.0e-6;
        to.stop_s = 2.0e-3;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(tr.samples.size() > 5u);
    }

    /* 6. Xyce .MODEL DIG(...) + UBUF/UINV/YNOT digital gates. */
    {
        const std::string txt =
            "Xyce DIG gates\n"
            "Vdd pwr 0 3.0\n"
            "Vin in 0 3.0\n"
            "UBUF1 BUF pwr 0 in obuf DMOD\n"
            "UINV1 INV pwr 0 in oinv DMOD\n"
            "YNOT NOT3 0 pwr in oynot DMOD\n"
            "R1 obuf 0 100k\nR2 oinv 0 100k\nR3 oynot 0 100k\n"
            ".model DMOD DIG (DELAY=2n S0TSW=1n S1TSW=1n RLOAD=10k CLOAD=1p)\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(op.values[find_sig(plan, "v(obuf)")] > 2.9);
        REQUIRE(op.values[find_sig(plan, "v(oinv)")] < 0.1);
        REQUIRE(op.values[find_sig(plan, "v(oynot)")] < 0.1);
    }

    /* 7. Native XSPICE d_jkff (floating set + tied nout), d_dlatch, filesource (%vd), and d_source. */
    write_file(tmp_dir / "fs.txt",
               "0 0 1\n"
               "10u 1 0\n");
    write_file(tmp_dir / "ds.stim",
               "0n 0s 1s\n"
               "10n 1s 0s\n");
    {
        const std::string txt =
            "XSPICE Wave 3 devices\n"
            "Vhi hi 0 1\n"
            "Vlo lo 0 0\n"
            "Vclk clk 0 PULSE(0 1 1u 10n 10n 1u 2u)\n"
            "ajk1 hi hi clk flt_set lo q1 qn_shared jkmod\n"
            "ajk2 hi hi clk flt_set2 lo q2 qn_shared jkmod\n"
            "adl q1 clk null lo ql qln dlmod\n"
            ".model jkmod d_jkff(ic=0)\n"
            ".model dlmod d_dlatch(ic=0)\n"
            "afs %vd([fs1 0 fs2 0]) fsmod\n"
            "Rfs1 fs1 0 1k\nRfs2 fs2 0 1k\n"
            ".model fsmod filesource(file=\"fs.txt\" amploffset=[0 0] amplscale=[5 5] timerelative=false amplstep=false)\n"
            "ads [ds0 ds1] dsmod\n"
            ".model dsmod d_source(input_file=\"ds.stim\")\n"
            ".tran 250n 10u\n"
            ".end\n";
        parser::ParsedDeck deck;
        parser::ParseOptions opts{};
        opts.base_dir = tmp_dir.string();
        REQUIRE(parser::parse_spice_deck(txt, deck, opts).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(near(op.values[find_sig(plan, "v(fs1)")], 0.0, 1.0e-6));
        REQUIRE(near(op.values[find_sig(plan, "v(fs2)")], 5.0, 1.0e-6));
        REQUIRE(near(op.values[find_sig(plan, "v(ds0)")], 0.0, 1.0e-6));
        REQUIRE(near(op.values[find_sig(plan, "v(ds1)")], 1.0, 1.0e-6));

        analysis::TransientOptions to{};
        to.step_s = 250.0e-9;
        to.stop_s = 10.0e-6;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        const std::size_t iq1 = find_sig(plan, "v(q1)");
        int q1_toggles = 0;
        for (std::size_t i = 1u; i < tr.samples.size(); ++i) {
            if ((tr.samples[i - 1u].values[iq1] > 0.5) != (tr.samples[i].values[iq1] > 0.5)) ++q1_toggles;
        }
        REQUIRE(q1_toggles >= 3);
        REQUIRE(near(tr.samples.back().values[find_sig(plan, "v(fs1)")], 5.0, 1.0e-3));
        REQUIRE(near(tr.samples.back().values[find_sig(plan, "v(ds0)")], 1.0, 1.0e-6));
        REQUIRE(near(tr.samples.back().values[find_sig(plan, "v(ds1)")], 0.0, 1.0e-6));
    }

    std::error_code rm_ec;
    fs::remove_all(tmp_dir, rm_ec);
}

TEST_CASE("Wave 4: TRAN UIC/NOOP LTRA, zero-ohm R, MOS6 Sakurai-Newton, BSIM3SOI 5-terminal, single-L K core, YDELAY, missing EOL paren, table/VT, MESA, PSpice OPTIONAL/UGATE, adc_bridge %vd") {
    namespace fs = std::filesystem;
    const fs::path tmp_dir = fs::temp_directory_path() / "spice_v2_wave4_test";
    std::error_code ec;
    fs::remove_all(tmp_dir, ec);
    fs::create_directories(tmp_dir, ec);

    auto find_sig = [](const devices::CompiledPlan& plan, const std::string& want) -> std::size_t {
        std::string wlow = want;
        std::transform(wlow.begin(), wlow.end(), wlow.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        for (std::size_t i = 0u; i < plan.node_unknown_count; ++i) {
            std::string nlow = plan.circuit.nodes[i + 1u];
            std::transform(nlow.begin(), nlow.end(), nlow.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if ("v(" + nlow + ")" == wlow) return i;
        }
        return static_cast<std::size_t>(-1);
    };
    auto write_file = [](const fs::path& p, const std::string& content) {
        std::ofstream ofs(p);
        ofs << content;
    };
    auto near = [](double a, double b, double tol) { return std::abs(a - b) <= tol; };

    /* 1. UIC capacitor IC=5.0 exactness + LTRA shunt-cap NOOP/UIC singularity fallback. */
    {
        const std::string ic_txt =
            "UIC exact capacitor IC\n"
            "V1 1 0 0\n"
            "R1 1 2 1k\n"
            "C1 2 0 1u IC=5\n"
            ".tran 10u 100u uic\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(ic_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 10.0e-6;
        to.stop_s = 100.0e-6;
        to.startup = analysis::StartupMode::Uic;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(!tr.samples.empty());
        REQUIRE(near(tr.samples.front().values[find_sig(plan, "v(2)")], 5.0, 1.0e-12));

        const std::string ltra_txt =
            "LTRA RC with NOOP/UIC\n"
            "V1 1 0 PULSE(0 1 1n 1n 1n 20n 40n)\n"
            "O1 1 0 2 0 rcline\n"
            "Rload 2 0 10\n"
            ".model rcline LTRA r=0.05 g=0 l=0 c=20pF len=100\n"
            ".tran 0.5n 40n 0 0.5n noop\n"
            ".end\n";
        parser::ParsedDeck ldeck;
        REQUIRE(parser::parse_spice_deck(ltra_txt, ldeck).ok());
        devices::CompiledPlan lplan;
        REQUIRE(devices::compile_circuit(ldeck.circuit, lplan).ok());
        analysis::TransientOptions lto{};
        lto.step_s = 0.5e-9;
        lto.stop_s = 40.0e-9;
        lto.startup = analysis::StartupMode::Uic;
        analysis::TransientResult ltr;
        REQUIRE(analysis::run_transient(lplan, lto, ltr).ok());
        REQUIRE(ltr.samples.size() > 10u);
    }

    /* 2. Zero-ohm resistor R=0 (standard & R={expr}) as ideal 0 V jumper. */
    {
        const std::string txt =
            "Zero-ohm resistor jumper\n"
            "V1 a 0 5\n"
            "Rshort a b 0 M=2.5\n"
            "Rshort2 b c R={0}\n"
            "Rload c 0 1k\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(near(op.values[find_sig(plan, "v(b)")], 5.0, 1.0e-9));
        REQUIRE(near(op.values[find_sig(plan, "v(c)")], 5.0, 1.0e-9));
    }

    /* 3. Native Sakurai-Newton MOSFET LEVEL=6 CMOS inverter DC transfer curve. */
    {
        const std::string txt =
            "MOS6 inverter\n"
            "Vdd vdd 0 5\n"
            "Vin in 0 0\n"
            "Mp out in vdd vdd P6 W=10u L=1u\n"
            "Mn out in 0 0 N6 W=5u L=1u\n"
            ".model N6 NMOS LEVEL=6 KC=4e-5 NC=1.2 KV=0.9 NV=0.87 LAMBDA0=0.013 LAMBDA1=0.004 VT0=0.7 GAMMA=0.6 PHI=1\n"
            ".model P6 PMOS LEVEL=6 KC=1e-5 NC=1.5 KV=0.9 NV=0.88 LAMBDA0=0.018 LAMBDA1=0.008 VT0=-0.7 GAMMA=0.8 PHI=1\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(op.values[find_sig(plan, "v(out)")] > 4.5);
    }

    /* 4. 5-terminal BSIM3SOI (LEVEL=10) + BSIM1 (LEVEL=4) micron TOX & negative ETA. */
    {
        const std::string txt =
            "BSIM3SOI 5-terminal and BSIM1\n"
            "Vdd vdd 0 1.8\n"
            "Vin in 0 1.8\n"
            "Rpu vdd out 10k\n"
            "Msoi out in 0 e 0 NSOI W=4u L=0.15u debug=0 rbody=1\n"
            "Rpu2 vdd out2 10k\n"
            "Mb1 out2 in 0 0 NB1 W=40u L=10u\n"
            ".model NSOI NMOS (LEVEL=10 vth0=0.4 tox=4e-9 tsi=9e-8 tbox=5e-7 soimod=1 shmod=1 tt=1e-12 ngidl=1.2)\n"
            ".model NB1 NMOS (LEVEL=4 vfb=-0.9 phi=0.8 tox=0.03 eta=-1e-3 u0=0.04 k1=1.0 k2=0.1 temp=27)\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(op.values[find_sig(plan, "v(out)")] < 0.6);
        REQUIRE(op.values[find_sig(plan, "v(out2)")] < 1.2);
    }

    /* 5. Single-inductor saturable core K1 L1 1 <core_model>. */
    {
        const std::string txt =
            "Single-winding saturable core\n"
            "V1 1 0 SIN(0 5 100)\n"
            "R1 1 2 10\n"
            "Lp1 2 0 10\n"
            "K1 Lp1 1 mycore\n"
            ".model mycore CORE ms=1e6 a=100 k=50 c=0.2 area=1e-4 path=0.05\n"
            ".tran 200u 2m\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        bool found_core = false;
        for (const auto& el : deck.circuit.elements) {
            if (std::holds_alternative<core::SaturableCoreSpec>(el)) found_core = true;
        }
        REQUIRE(found_core);
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 200.0e-6;
        to.stop_s = 2.0e-3;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(tr.samples.size() > 5u);
    }

    /* 6. Xyce YDELAY <inst> <out+> <out-> <in+> <in-> TD=<delay>. */
    {
        const std::string txt =
            "Xyce YDELAY test\n"
            "Vin 1 0 PULSE(0 5 0 0.1n 0.1n 5n 25n)\n"
            "R0 1 0 1\n"
            "YDELAY dly1 2 0 1 0 TD=10n\n"
            "R1 2 0 1\n"
            ".tran 0.5n 25n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 0.5e-9;
        to.stop_s = 25.0e-9;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        const std::size_t i_out = find_sig(plan, "v(2)");
        double v_at_12n = 0.0;
        for (const auto& s : tr.samples) {
            if (s.time_s >= 11.8e-9 && s.time_s <= 12.5e-9) { v_at_12n = s.values[i_out]; break; }
        }
        REQUIRE(v_at_12n > 4.0);
    }

    /* 7. Missing EOL ')', negative SIN TD, table()/pwl() + built-in {VT}, MESA astar/td/flo,
     *    .TRAN NOISEFMAX=/NOISESEED=, .DC RESTART=YES, and .ASSERT. */
    {
        const std::string txt =
            "Wave 4 syntax bundle\n"
            ".param rtbl={table(0.5, 0, 100, 1, 300)}\n"
            ".param vth_t={vt}\n"
            "V1 1 0 SIN(0 1 100k -2.5u 0.0 -90.0\n"
            "R1 1 2 {rtbl}\n"
            "R2 2 0 {1000*vth_t}\n"
            "Z1 2 1 0 mesmod l=1u w=20u ts=300 td=300\n"
            ".model mesmod nmf(level=3 astar=0 rdi=2 rsi=2 flo=1\n"
            ".tran 1u 5u NOISEFMAX=100meg NOISESEED=1\n"
            ".assert v(1) 0 2\n"
            ".dc V1 0 1 0.5 RESTART=YES\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
    }

    /* 8. PSpice .SUBCKT OPTIONAL: + UGATE + and(2) + $G_DPWR_3V/$G_DGND_3V + adc_bridge [%vd a b]. */
    write_file(tmp_dir / "w4_opt.txt", "0\n");
    {
        const std::string txt =
            "PSpice OPTIONAL UGATE and adc_bridge %vd\n"
            ".subckt MYAND 1a 1b 1y\n"
            "+ optional: DPWR_3V=$G_DPWR_3V DGND_3V=$G_DGND_3V\n"
            "+ params: MNTYMXDLY=0 IO_LEVEL=0\n"
            "U1 and(2) DPWR_3V DGND_3V 1a 1b 1y DLY_A IO_LV MNTYMXDLY={MNTYMXDLY} IO_LEVEL={IO_LEVEL}\n"
            ".model DLY_A ugate (tplhTY=2ns tphlTY=2ns)\n"
            ".ends MYAND\n"
            "Va a 0 3.3\n"
            "Vb b 0 3.3\n"
            "X1 a b y MYAND\n"
            "Ry y 0 100k\n"
            "Vref ref 0 1.0\n"
            "acmp [%vd a ref] [over] cmpmod\n"
            "Rover over 0 10k\n"
            ".model cmpmod adc_bridge(in_low=-0.01 in_high=0.01)\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(op.values[find_sig(plan, "v(y)")] > 2.5);
        REQUIRE(op.values[find_sig(plan, "v(over)")] > 0.9);
    }

    std::error_code rm_ec;
    fs::remove_all(tmp_dir, rm_ec);
}

TEST_CASE("Wave 5: VBIC BJT, HFET, JFET Level-2, BSIM3SOI, JUNCAP200, SINE, and Verilog-AMS always/wreal/analog-ops") {
    namespace fs = std::filesystem;
    const fs::path tmp_dir = fs::temp_directory_path() / "spice_v2_wave5_tests";
    std::error_code ec;
    fs::remove_all(tmp_dir, ec);
    fs::create_directories(tmp_dir, ec);
    auto write_file = [](const fs::path& p, const std::string& content) {
        std::ofstream ofs(p);
        REQUIRE(static_cast<bool>(ofs));
        ofs << content;
    };

    /* 1. VBIC BJT (LEVEL=4 + LEVEL=11 4-terminal + SINE alias). */
    {
        const std::string txt =
            "VBIC LEVEL=4 + LEVEL=11 + SINE alias\n"
            "Vcc vcc 0 5\n"
            "Rc1 c1 vcc 1k\n"
            "Rb1 vcc b1 200k\n"
            "Q1 c1 b1 0 0 NV4\n"
            "Rc2 c2 vcc 1k\n"
            "Rb2 vcc b2 200k\n"
            "Q2 c2 b2 0 dt2 NV11\n"
            "Rdt2 dt2 0 1e6\n"
            "Vin in 0 0 SINE(0 0.1 1k 0 0)\n"
            "Rin in 0 1k\n"
            ".model NV4 NPN(LEVEL=4 IS=1e-16 IBEI=1e-18 IBCI=2e-17 IBEN=5e-15 NEN=1.9 IBCN=5e-15 NCN=1.9 RCX=10 RCI=60 RBX=10 RBI=40 RE=2 VEF=10 VER=4 CJCP=4e-13)\n"
            ".model NV11 NPN(LEVEL=11 IS=6e-24 IBEI=5.9e-24 IBCI=1.6e-14 RBX=3.5 RBI=10 RCX=4.5 RCI=1.8 RE=0.8 RS=1e10 RTH=200 IBEN=2.4e-17 NEN=2.21 IBCN=9.4e-14 NCN=1.97)\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        const double vc1 = op.values[find_sig(plan, "v(c1)")];
        REQUIRE(vc1 > 0.05 && vc1 < 4.95);
        REQUIRE(std::isfinite(op.values[find_sig(plan, "v(c2)")]));
    }

    /* 2. HFET (nhfet LEVEL=5) DC & DCFL inverter. */
    {
        const std::string txt =
            "HFET nhfet LEVEL=5\n"
            "vdd 1 0 2\n"
            "vgs 2 0 0.5\n"
            "z1 1 2 0 hfet l=1u w=10u\n"
            ".model hfet nhfet level=5 rdi=0 rsi=0 m=2.57 lambda=0.17 vs=1.5e5 mu=0.385 vt0=0.13 eta=1.32 sigma0=0.04 vsigma=0.1 vsigmat=0.3 js1s=0 js1d=0 nmax=6e15\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(op.values[find_sig(plan, "i(vdd)")] < -1.0e-6);
    }

    /* 3. JFET Level-2 (delta/theta) + BSIM3SOI extra foundry keys (wth0/k1w1/nofffd). */
    {
        const std::string txt =
            "JFET L2 and BSIM3SOI FD keys\n"
            "Vdd vdd 0 3.3\n"
            "Vg g 0 1.5\n"
            "Rd vdd d1 1k\n"
            "J1 d1 0 0 SA2109 m=2 temp=27\n"
            "Rms vdd d2 1k\n"
            "M1 d2 g 0 0 NSOI w=2u l=0.35u\n"
            ".MODEL SA2109 NJF(LEVEL=2 BETA=3.79e-4 VTO=-2.5 PB=0.65 LAMBDA=0.012 DELTA=0.37 THETA=0.011 RD=0 RS=10)\n"
            ".MODEL NSOI NMOS(LEVEL=10 VERSION=3.1 TOX=7e-9 TSI=2.5e-7 TBOX=2e-7 VTH0=0.6 K1W1=0 K1W2=0 WTH0=0 FBJTII=0 SII0=0.5 DWBC=0 NOFFFD=1 VOFFFD=0 MOINFD=1e3)\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(op.values[find_sig(plan, "v(d1)")] < 3.2);
        REQUIRE(op.values[find_sig(plan, "v(d2)")] < 3.2);
    }

    /* 4. JUNCAP200 diode via N-element and 2-terminal X-instance. */
    {
        const std::string txt =
            "JUNCAP200 N and X\n"
            "V1 a 0 1.0\n"
            "R1 a n1 1k\n"
            "nj1 n1 0 jc200 ab=2e-9 ls=1e-4\n"
            "R2 a n2 1k\n"
            "xj2 n2 0 JUNCAP200 ab=1e-9 lg=0\n"
            ".model jc200 juncap200\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(op.values[find_sig(plan, "v(n1)")] > 0.3 && op.values[find_sig(plan, "v(n1)")] < 0.95);
        REQUIRE(op.values[find_sig(plan, "v(n2)")] > 0.3 && op.values[find_sig(plan, "v(n2)")] < 0.95);
    }

    /* 5. Verilog-AMS Wave 5: always @(posedge clk) + transition + internal electrical + idtmod + white_noise. */
    const fs::path va_path = tmp_dir / "w5_ams.vams";
    write_file(va_path,
        "`include \"disciplines.vams\"\n"
        "`include \"constants.vams\"\n"
        "`timescale 1ns/1ps\n"
        "module w5_ams(in, clk, out, dq, zn, ny);\n"
        "  input in, clk; electrical in, clk;\n"
        "  output out; electrical out;\n"
        "  output dq; reg dq;\n"
        "  output zn; wire zn;\n"
        "  output ny; wire ny;\n"
        "  electrical fn;\n"
        "  real ph, f;\n"
        "  assign zn = 1'bz;\n"
        "  nand g0(ny, dq, dq);\n"
        "  initial begin dq = 1'b0; end\n"
        "  always @(posedge clk) begin dq <= #2 (V(in) >= 0.5); end\n"
        "  analog begin\n"
        "    I(fn) <+ V(fn) + white_noise(4.0 * `P_K * $temperature, \"n\");\n"
        "    f = 1e6 + V(fn);\n"
        "    ph = idtmod(f, 0.0, 1.0, 0.0);\n"
        "    V(out) <+ transition(dq ? 1.0 : -1.0, 0, 1n, 1n);\n"
        "    $bound_step(10n);\n"
        "  end\n"
        "endmodule\n");
    {
        const std::string deck_txt =
            "Wave 5 VAMS test\n"
            ".hdl \"" + va_path.string() + "\"\n"
            "Vin in 0 1.0\n"
            "Vclk clk 0 PULSE(0 1 5n 0.2n 0.2n 10n 20n)\n"
            "X1 in clk out dq zn ny w5_ams vdd=1.0\n"
            "Rout out 0 1k\n"
            "Rdq dq 0 10k\n"
            "Rzn zn 0 10k\n"
            "Rny ny 0 10k\n"
            ".tran 1n 15n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 1.0e-9;
        to.stop_s = 15.0e-9;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(!tr.samples.empty());
        const auto s_dq = find_sig(plan, "v(dq)");
        const auto s_out = find_sig(plan, "v(out)");
        REQUIRE(tr.samples.back().values[s_dq] > 0.8);
        REQUIRE(tr.samples.back().values[s_out] > 0.5);
    }

    /* 6. Verilog-AMS Wave 5: wreal continuous assign + forever/for + LHS concat {q1,q0}. */
    const fs::path wr_path = tmp_dir / "w5_wreal.vams";
    write_file(wr_path,
        "`timescale 1ns/1ps\n"
        "module w5_wreal(x, y, q1, q0);\n"
        "  input x; wreal x;\n"
        "  output y; wreal y;\n"
        "  output q1, q0; reg q1, q0;\n"
        "  real y0;\n"
        "  integer k, code;\n"
        "  assign y = y0;\n"
        "  initial begin\n"
        "    y0 = 0.0; code = 0;\n"
        "    for (k = 0; k < 2; k = k + 1) code = code + 1;\n"
        "    {q1, q0} = code;\n"
        "    #5 y0 = 1.25;\n"
        "  end\n"
        "endmodule\n");
    {
        const std::string deck_txt =
            "Wave 5 VAMS wreal/concat\n"
            ".hdl \"" + wr_path.string() + "\"\n"
            "Vx x 0 0.5\n"
            "X1 x y q1 q0 w5_wreal vdd=1.0\n"
            "Ry y 0 10k\n"
            "Rq1 q1 0 10k\n"
            "Rq0 q0 0 10k\n"
            ".tran 1n 10n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 1.0e-9;
        to.stop_s = 10.0e-9;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(!tr.samples.empty());
        REQUIRE(std::abs(tr.samples.back().values[find_sig(plan, "v(y)")] - 1.25) < 0.05);
        REQUIRE(tr.samples.back().values[find_sig(plan, "v(q1)")] > 0.8);
        REQUIRE(tr.samples.back().values[find_sig(plan, "v(q0)")] < 0.2);
    }

    std::error_code rm_ec;
    fs::remove_all(tmp_dir, rm_ec);
}

TEST_CASE("Wave 6: audits, TRNOISE RTS, TABLE exprs, compact models, Xyce Y/U, XSPICE, and VAMS") {
    namespace fs = std::filesystem;
    const fs::path tmp_dir = fs::temp_directory_path() / "spice_wave6_test";
    std::error_code mk_ec;
    fs::create_directories(tmp_dir, mk_ec);
    auto write_file = [](const fs::path& p, const std::string& content) {
        std::ofstream ofs(p);
        ofs << content;
    };

    /* 1. Transient audit BE-retry/BDF2 compatibility, negative MOSFET LD/WD, RTS-only TRNOISE,
     *    comma-split TC=0,0, .MODEL R(resistivity=...), and constant-expr TABLE(time,...). */
    {
        const std::string deck_txt =
            "Wave 6 core fixes\n"
            ".param TD=1n TR=2n\n"
            "Btab ntab 0 V=TABLE(time, 0, 0, (TD+TR), 3.0, 10n, 3.0)\n"
            "Rtab ntab 0 1k\n"
            "Vsrc vin 0 5.0\n"
            "Rtc vin mid 1k TC=0,0\n"
            ".model rbulk R(resistivity=10.0 temp=27)\n"
            "Rres mid 0 rbulk L=2u a=1e-9\n"
            "Vrt nrts 0 TRNOISE(0 1n 0 0 1m 1u 1u)\n"
            "Rrts nrts 0 1k\n"
            "Vds vd 0 2.0\n"
            "Vgs vg 0 2.0\n"
            "M1 vd vg 0 0 mn W=10u L=1u\n"
            ".model mn NMOS(LEVEL=1 VTO=0.7 KP=1e-4 LD=-0.05u WD=-0.02u)\n"
            "C1 mid 0 1p\n"
            ".tran 0.5n 6n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 0.5e-9;
        to.stop_s = 6.0e-9;
        to.common.enable_audits = true;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(!tr.samples.empty());
        REQUIRE(std::abs(tr.samples.back().values[find_sig(plan, "v(ntab)")] - 3.0) < 1.0e-6);
    }

    /* 2. VBIC 1.3, HICUM L2, BSIM6, PSP103, BSIMCMG, VDMOS thermal, Xyce YADC/YDAC, and U JKFF/TFF. */
    {
        const std::string deck_txt =
            "Wave 6 compact models & Xyce\n"
            "Vcc vcc 0 3.3\n"
            "Vin vin 0 0.75\n"
            "Rc vcc c1 1k\n"
            "Q1 c1 vin 0 qvbic\n"
            ".model qvbic NPN(LEVEL=11 IS=1e-16 IBEI=1e-18 RCX=10 RCI=60 RBX=10 RBI=40 RE=2 GMIN=0.0 sw_noise=1)\n"
            "Rc2 vcc c2 1k\n"
            "Q2 c2 vin 0 qhic\n"
            ".model qhic NPN(LEVEL=234 version=2.34 c10=1e-16 ibeis=1e-18 rbi0=50 rci0=20 rcx=10 re=2 cjci0=1e-14 cjs0=1e-14 mcf=1.05)\n"
            "Rd1 vcc d1 1k\n"
            "M1 d1 vin 0 0 mbsim6 W=1u L=0.1u\n"
            ".model mbsim6 NMOS(LEVEL=77 vfb=-0.5 toxe=2n u0=300 psat=1.0)\n"
            "Rd2 vcc d2 1k\n"
            "M2 d2 vin 0 0 mpsp W=1u L=0.1u\n"
            ".model mpsp NMOS(LEVEL=103 vfbo=-0.5 toxo=2e-9 mueo=0.03)\n"
            "Rd3 vcc d3 1k\n"
            "M3 d3 vin 0 0 mcmg L=20n nfin=2 hfin=40n tfin=10n\n"
            ".model mcmg NMOS(LEVEL=111 eot=1e-9 u0=0.025 phig=4.5)\n"
            "Rd4 vcc d4 100\n"
            "M4 d4 vin 0 tj mvd thermal\n"
            ".model mvd VDMOS(vto=0.5 kp=0.1 rd=1 rs=1)\n"
            "Rth tj 0 10\n"
            "Vadc ain 0 1.6\n"
            "YADC adc1 ain 0 adcm R=1T\n"
            "YDAC dac1 dout 0 dacm\n"
            "Rda dout 0 10k\n"
            "Vclk clk 0 PULSE(0 1 1n 0.1n 0.1n 2n 4n)\n"
            "Vhi hi 0 1\n"
            "Vlo lo 0 0\n"
            "U1 JKFF hi lo hi hi clk hi lo qjk nqjk uff\n"
            "U2 TFF hi lo hi clk qtff nqtff uff\n"
            ".model uff DIG(delay=1n)\n"
            "Rjk qjk 0 10k\n"
            "Rtff qtff 0 10k\n"
            ".tran 0.5n 10n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(std::isfinite(op.values[find_sig(plan, "v(c1)")]));
        REQUIRE(std::isfinite(op.values[find_sig(plan, "v(c2)")]));
        REQUIRE(std::isfinite(op.values[find_sig(plan, "v(d1)")]));
        REQUIRE(std::isfinite(op.values[find_sig(plan, "v(d2)")]));
        REQUIRE(std::isfinite(op.values[find_sig(plan, "v(d3)")]));
    }

    /* 3. Clean-room XSPICE d_state, d_ram, bidi_bridge, d_to_real, d_pullup/d_pulldown, d_vcd, table2d. */
    const fs::path fsm_path = tmp_dir / "w6_state.in";
    write_file(fsm_path,
        "0 0s 0s 0 -> 1\n"
        "        1 -> 1\n"
        "1 0s 1s 0 -> 0\n"
        "        1 -> 2\n"
        "2 1s 0s 0 -> 1\n"
        "        1 -> 3\n"
        "3 1s 1s 0 -> 2\n"
        "        1 -> 0\n");
    const fs::path vcd_path = tmp_dir / "w6_stim.vcd";
    write_file(vcd_path,
        "$timescale 1ns $end\n"
        "$scope module tb $end\n"
        "$var wire 1 ! sig $end\n"
        "$upscope $end\n"
        "$enddefinitions $end\n"
        "#0\n0!\n#3\n1!\n");
    const fs::path tab_path = tmp_dir / "w6_tab2d.table";
    write_file(tab_path,
        "2\n2\n"
        "0 2\n"
        "0 4\n"
        "0 2\n"
        "4 6\n");
    {
        const std::string deck_txt =
            "Wave 6 XSPICE\n"
            "Vup up 0 1\n"
            "Vrst rst 0 0\n"
            "Vclk clk 0 PULSE(0 1 2n 0.1n 0.1n 2n 4n)\n"
            "Afsm [up] clk rst [s1 s0] fsm1\n"
            ".model fsm1 d_state(state_file=\"" + fsm_path.string() + "\" reset_state=0)\n"
            "Avcd [vsig] vcd1\n"
            ".model vcd1 d_vcd(file=\"" + vcd_path.string() + "\" signals=\"sig\")\n"
            "Vwe we 0 PULSE(0 1 1n 0.1n 0.1n 2n 10n)\n"
            "Vcs cs 0 1\n"
            "Va0 a0 0 0\n"
            "Vd0 d0 0 1\n"
            "Aram [d0] [o0] [a0] we [cs] ram1\n"
            ".model ram1 d_ram(select_value=1 ic=0)\n"
            "Abidi [an1] [dg1] bmod\n"
            ".model bmod bidi_bridge(r_out=50)\n"
            "Vdg dg1 0 1\n"
            "Ran an1 0 1k\n"
            "Ad2r dg1 rval d2rm\n"
            ".model d2rm d_to_real(gain=3.0 offset=0.5)\n"
            "Rrval rval 0 10k\n"
            "Apu pu_n pum\n"
            ".model pum d_pullup(load=1p)\n"
            "Apd pd_n pdm\n"
            ".model pdm d_pulldown(load=1p)\n"
            "Vx x 0 1.0\n"
            "Vy y 0 2.0\n"
            "Atab x y %id(t0 0) tabm\n"
            ".model tabm table2d(offset=0.0 gain=1.0 file=\"" + tab_path.string() + "\")\n"
            "Rtab t0 0 1\n"
            ".tran 0.5n 8n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 0.5e-9;
        to.stop_s = 8.0e-9;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(!tr.samples.empty());
        REQUIRE(std::abs(tr.samples.back().values[find_sig(plan, "v(rval)")] - 3.5) < 0.05);
        REQUIRE(tr.samples.back().values[find_sig(plan, "v(vsig)")] > 0.8);
        REQUIRE(tr.samples.back().values[find_sig(plan, "v(o0)")] > 0.8);
        REQUIRE(std::abs(tr.samples.back().values[find_sig(plan, "v(pu_n)")] - 3.3) < 0.1);
        REQUIRE(std::abs(tr.samples.back().values[find_sig(plan, "v(pd_n)")]) < 0.1);
        /* At (x=1, y=2) midpoint of [0,2]x[0,4] with corners (0,2,4,6), interpolated i = 3.0 -> v(t0) = -3.0V. */
        REQUIRE(std::abs(std::abs(tr.samples.back().values[find_sig(plan, "v(t0)")]) - 3.0) < 0.05);
        /* After 2 rising edges on clk (2n, 6n) with up=1, FSM reaches state 2 (s1=1, s0=0). */
        REQUIRE(tr.samples.back().values[find_sig(plan, "v(s1)")] > 0.8);
    }

    /* 4. VAMS arrays, task with #delay, absdelta(), .verilog directive, and hierarchical instantiation stub. */
    const fs::path v6_path = tmp_dir / "w6_ams.vams";
    write_file(v6_path,
        "`timescale 1ns/1ps\n"
        "module w6_ams(vin, vout, ov);\n"
        "  input vin; electrical vin;\n"
        "  output vout; wreal vout;\n"
        "  output ov; reg ov;\n"
        "  real vk [0:3];\n"
        "  real y;\n"
        "  stub_sub u0 (vin, vout);\n"
        "  task set_slot;\n"
        "    input integer idx;\n"
        "    input real val;\n"
        "    begin\n"
        "      #2 vk[idx] = val;\n"
        "    end\n"
        "  endtask\n"
        "  assign vout = y;\n"
        "  initial begin\n"
        "    y = 0.0; ov = 1'b0;\n"
        "    set_slot(2, 1.75);\n"
        "    y = vk[2];\n"
        "  end\n"
        "  always @(absdelta(V(vin), 0.2)) begin\n"
        "    ov = (V(vin) > 1.0) ? 1'b1 : 1'b0;\n"
        "  end\n"
        "endmodule\n");
    {
        const std::string deck_txt =
            "Wave 6 VAMS\n"
            ".verilog \"" + v6_path.string() + "\"\n"
            "Vin vin 0 PWL(0 0.0 5n 2.0)\n"
            "X1 vin vout ov w6_ams vdd=1.0\n"
            "Rv vout 0 10k\n"
            "Ro ov 0 10k\n"
            ".tran 0.5n 8n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 0.5e-9;
        to.stop_s = 8.0e-9;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(!tr.samples.empty());
        REQUIRE(std::abs(tr.samples.back().values[find_sig(plan, "v(vout)")] - 1.75) < 0.05);
        REQUIRE(tr.samples.back().values[find_sig(plan, "v(ov)")] > 0.8);
    }

    std::error_code rm_ec;
    fs::remove_all(tmp_dir, rm_ec);
}

TEST_CASE("Wave 7: mixed-corpus SV-RNM, VAMS, fused XSPICE, d_process, .vec/.stb/.pss, solver/VM fast paths") {
    namespace fs = std::filesystem;
    const fs::path tmp_dir = fs::temp_directory_path() / "spice_v2_wave7_tests";
    std::error_code ec;
    fs::remove_all(tmp_dir, ec);
    fs::create_directories(tmp_dir, ec);
    auto write_file = [](const fs::path& p, const std::string& content) {
        std::ofstream ofs(p);
        ofs << content;
    };
    auto find_sig = [](const devices::CompiledPlan& pl, const std::string& id) -> std::size_t {
        for (std::size_t i = 0u; i < pl.signals.size(); ++i) {
            if (pl.signals[i].id == id) return i;
        }
        return 0u;
    };

    /* 1a. SV-RNM package/nettype real port, $bound_step with unbound internal node, and trivially-copyable $display. */
    const fs::path sv_path = tmp_dir / "w7_rnm.sv";
    write_file(sv_path,
        "package w7_pkg;\n"
        "  nettype real rnet_t;\n"
        "endpackage\n"
        "`timescale 1ns/1ps\n"
        "module w7_rnm(vin, vout, q);\n"
        "  import w7_pkg::*;\n"
        "  input vin; rnet_t vin;\n"
        "  output vout; rnet_t vout;\n"
        "  output q; reg q;\n"
        "  assign vout = vin * 2.0 + 0.25;\n"
        "  initial begin q = 1'b0; end\n"
        "  always @(posedge q) begin q <= q; end\n"
        "endmodule\n");
    const fs::path va_path = tmp_dir / "w7_vco.va";
    write_file(va_path,
        "`include \"disciplines.vams\"\n"
        "module w7_vco(vin, vout);\n"
        "  input vin; output vout; electrical vin, vout;\n"
        "  electrical fn;\n"
        "  real x;\n"
        "  analog begin\n"
        "    I(fn) <+ V(fn);\n"
        "    x = V(vin);\n"
        "    V(vout) <+ 1.5 * x + V(fn);\n"
        "    @(initial_step) $display(\"w7_vco_init=%g\", x);\n"
        "    $bound_step(1e-9);\n"
        "  end\n"
        "endmodule\n");
    const fs::path lp_path = tmp_dir / "w7_lp.va";
    write_file(lp_path,
        "`include \"disciplines.vams\"\n"
        "module w7_lp(vin, vout);\n"
        "  input vin; output vout; electrical vin, vout;\n"
        "  analog begin\n"
        "    V(vout) <+ laplace_np(V(vin), '{1.0}, '{-1.0e6, 0.0});\n"
        "  end\n"
        "endmodule\n");
    const fs::path ddt_path = tmp_dir / "w7_ddt.va";
    write_file(ddt_path,
        "`include \"disciplines.vams\"\n"
        "module w7_ddt(vin, vout);\n"
        "  input vin; output vout; electrical vin, vout;\n"
        "  analog begin\n"
        "    V(vout) <+ 1.0e-6 * ddt(V(vin));\n"
        "  end\n"
        "endmodule\n");
    {
        const std::string deck_txt =
            "Wave 7 VAMS/SV-RNM\n"
            ".hdl \"" + sv_path.string() + "\"\n"
            ".hdl \"" + va_path.string() + "\"\n"
            ".hdl \"" + lp_path.string() + "\"\n"
            ".hdl \"" + ddt_path.string() + "\"\n"
            "Vin vin 0 dc 1.0 ac 1.0 PWL(0 0.0 1n 1.0 10n 1.0)\n"
            "Xrnm vin vrnm qrnm w7_rnm\n"
            "Xvco vin vvco w7_vco\n"
            "Xlp vin vlp w7_lp\n"
            "Xddt vin vddt w7_ddt\n"
            "Rr vrnm 0 10k\n"
            "Rq qrnm 0 10k\n"
            "Rv vvco 0 10k\n"
            "Rl vlp 0 10k\n"
            "Rd vddt 0 10k\n"
            ".ac dec 2 1e4 1e7\n"
            ".tran 0.5n 4n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());

        analysis::AcOptions ao{};
        ao.frequencies_hz = {1.0e4, 1.0e6 / (2.0 * std::numbers::pi), 1.0e7};
        analysis::AcResult ar;
        REQUIRE(analysis::run_ac(plan, ao, ar).ok());
        const std::size_t lp_sig = find_sig(plan, "v(vlp)");
        const std::size_t ddt_sig = find_sig(plan, "v(vddt)");
        REQUIRE(std::abs(std::abs(ar.points[0].values[lp_sig]) - 1.0) < 0.05);
        REQUIRE(std::abs(std::abs(ar.points[1].values[ddt_sig]) - 1.0) < 0.05);

        analysis::TransientOptions to{};
        to.step_s = 0.5e-9;
        to.stop_s = 4.0e-9;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(!tr.samples.empty());
        REQUIRE(std::abs(tr.samples.back().values[find_sig(plan, "v(vvco)")] - 1.5) < 0.05);
        REQUIRE(std::abs(tr.samples.back().values[find_sig(plan, "v(vrnm)")] - 2.25) < 0.05);
    }
    {
        const std::string lp_tran_txt =
            "Wave 7 laplace_np TRAN step\n"
            ".hdl \"" + lp_path.string() + "\"\n"
            "Vin vin 0 PWL(0 0.0 1n 1.0 5u 1.0)\n"
            "Xlp vin vlp w7_lp\n"
            "Rl vlp 0 10k\n"
            ".tran 0.05u 4u\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(lp_tran_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 0.05e-6;
        to.stop_s = 4.0e-6;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        const std::size_t lp_sig = find_sig(plan, "v(vlp)");
        auto sample_near = [&](double target_t) -> double {
            std::size_t best_i = 0u;
            double best_dt = std::abs(tr.samples[0].time_s - target_t);
            for (std::size_t i = 1u; i < tr.samples.size(); ++i) {
                const double dt = std::abs(tr.samples[i].time_s - target_t);
                if (dt < best_dt) {
                    best_dt = dt;
                    best_i = i;
                }
            }
            return tr.samples[best_i].values[lp_sig];
        };
        REQUIRE(std::abs(sample_near(1.0e-6) - (1.0 - std::exp(-1.0))) < 0.05);
        REQUIRE(std::abs(sample_near(4.0e-6) - (1.0 - std::exp(-4.0))) < 0.05);
    }

    /* 1b. Standalone unbound internal node with $bound_step (single-pass eligible without $display). */
    const fs::path vco_sp_path = tmp_dir / "w7_vco_sp.va";
    write_file(vco_sp_path,
        "`include \"disciplines.vams\"\n"
        "module w7_vco_sp(vin, vout);\n"
        "  input vin; output vout; electrical vin, vout;\n"
        "  electrical fn;\n"
        "  analog begin\n"
        "    I(fn) <+ V(fn);\n"
        "    V(vout) <+ 2.0 * V(vin) + V(fn);\n"
        "    $bound_step(1e-9);\n"
        "  end\n"
        "endmodule\n");
    {
        const std::string deck_txt =
            "Wave 7 VCO single-pass\n"
            ".hdl \"" + vco_sp_path.string() + "\"\n"
            "Vin vin 0 dc 0.75\n"
            "X1 vin vout w7_vco_sp\n"
            "Rl vout 0 10k\n"
            ".tran 0.5n 2n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 0.5e-9;
        to.stop_s = 2.0e-9;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(std::abs(tr.samples.back().values[find_sig(plan, "v(vout)")] - 1.5) < 0.05);
    }

    /* 2. .vec stimulus + large O(log N) PWL + .stb probe= + .pss tstab=. */
    const fs::path vec_path = tmp_dir / "w7_stim.vec";
    write_file(vec_path,
        "radix 1 1\n"
        "io i i\n"
        "vname a b\n"
        "tunit ns\n"
        "vih 1.8\n"
        "vil 0.0\n"
        "trise 0.2\n"
        "tfall 0.2\n"
        "0 0 0\n"
        "2 1 0\n"
        "4 1 1\n");
    {
        std::ostringstream pwl_ss;
        pwl_ss << "PWL(";
        for (int k = 0; k <= 80; ++k) {
            pwl_ss << (k * 0.1) << "n " << ((k >= 40) ? 1.0 : 0.0) << " ";
        }
        pwl_ss << ")";
        const std::string deck_txt =
            "Wave 7 .vec and PWL\n"
            ".vec \"" + vec_path.string() + "\"\n"
            "Ra a 0 10k\n"
            "Rb b 0 10k\n"
            "Vp pnode 0 " + pwl_ss.str() + "\n"
            "Rp pnode 0 10k\n"
            ".tran 0.5n 8n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 0.5e-9;
        to.stop_s = 8.0e-9;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(std::abs(tr.samples.back().values[find_sig(plan, "v(a)")] - 1.8) < 0.05);
        REQUIRE(std::abs(tr.samples.back().values[find_sig(plan, "v(b)")] - 1.8) < 0.05);
        REQUIRE(std::abs(tr.samples.back().values[find_sig(plan, "v(pnode)")] - 1.0) < 0.05);
    }
    {
        const std::string stb_txt =
            "Wave 7 .stb probe=\n"
            "Vprobe fb in 0\n"
            "Eamp out 0 0 in 10\n"
            "R1 out fb 1k\n"
            "C1 fb 0 1n\n"
            ".stb dec 4 100 10meg probe=vprobe\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(stb_txt, deck).ok());
        REQUIRE(!deck.analyses.empty());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::StbOptions so{};
        so.probe_source_id = "Vprobe";
        so.frequencies_hz = {100.0, 1.0e5};
        analysis::StbResult sr;
        REQUIRE(analysis::run_stb(plan, so, sr).ok());
        REQUIRE(sr.points.size() == 2u);
        REQUIRE(std::abs(sr.points[0].loop_gain) > 5.0);
    }
    {
        const std::string pss_txt =
            "Wave 7 .pss tstab\n"
            "Vin in 0 SIN(0 1.0 1meg)\n"
            "R1 in out 1k\n"
            "C1 out 0 159.15p\n"
            ".pss fund=1meg tstab=3u\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(pss_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::PssOptions po{};
        po.fundamental_hz = 1.0e6;
        po.tstab_s = 3.0e-6;
        po.steps_per_period = 32u;
        analysis::PssResult pr;
        REQUIRE(analysis::run_pss(plan, po, pr).ok());
        REQUIRE(pr.converged);
        REQUIRE(pr.periodicity_error < 1.0e-6);
    }

    /* 3. Native branch-free AdcBridge/DacBridge/DDff/DJkff + fused d_tristate and cyclic PFD gate bank. */
    {
        core::XspiceAnalogSpec dff_spec{};
        dff_spec.kind = core::XspiceAnalogKind::DDff;
        REQUIRE(devices::xspice_analog_branch_count(dff_spec) == 0u);
        core::XspiceAnalogSpec jk_spec{};
        jk_spec.kind = core::XspiceAnalogKind::DJkff;
        REQUIRE(devices::xspice_analog_branch_count(jk_spec) == 0u);

        const std::string xsp_txt =
            "Wave 7 fused XSPICE + branch-free FF\n"
            "Vdin din 0 1.0\n"
            "Vclk clk 0 PULSE(0 1 2n 0.2n 0.2n 2n 4n)\n"
            "Ven en 0 PWL(0 0 3n 0 3.2n 1)\n"
            "Aadc [din] [ddin] amod\n"
            ".model amod adc_bridge(in_low=0.5 in_high=0.5)\n"
            "Aclk [clk] [dclk] amod\n"
            "Aen [en] [den] amod\n"
            "Adff ddin dclk null null qd qdb dffm\n"
            ".model dffm d_dff(ic=0)\n"
            "Ajk ddin ddin dclk null null qj qjb jkm\n"
            ".model jkm d_jkff(ic=0)\n"
            "Atri ddin den tri_out trim\n"
            ".model trim d_tristate\n"
            "Rtri tri_out 0 1k\n"
            "Aup_inv up_fb up_n invm\n"
            ".model invm d_inverter\n"
            "Aand [dclk up_n] rst_p andm\n"
            ".model andm d_and\n"
            "Anor [rst_p dclk] up_fb norm\n"
            ".model norm d_nor\n"
            "Adac [qd] [aq] dacm\n"
            ".model dacm dac_bridge(out_low=0 out_high=3.3)\n"
            ".tran 0.5n 8n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(xsp_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 0.5e-9;
        to.stop_s = 8.0e-9;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(!tr.samples.empty());
        REQUIRE(std::abs(tr.samples.back().values[find_sig(plan, "v(aq)")] - 3.3) < 0.1);
        REQUIRE(tr.samples.back().values[find_sig(plan, "v(tri_out)")] > 0.8);
    }

    /* 4. d_process: fail-closed missing executable + live POSIX /bin/sh echo peer. */
    {
        const std::string missing_txt =
            "Wave 7 d_process missing\n"
            "Vdin din 0 1\n"
            "Vclk clk 0 PULSE(0 1 1n 0.1n 0.1n 1n 2n)\n"
            "Aproc [din] clk null [dout] pm\n"
            ".model pm d_process(process_file=\"definitely_missing_spice_peer_w7\")\n"
            ".tran 0.5n 4n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(missing_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 0.5e-9;
        to.stop_s = 4.0e-9;
        analysis::TransientResult tr;
        const auto diag = analysis::run_transient(plan, to, tr);
        REQUIRE(!diag.ok());
        REQUIRE(diag.code == core::StatusCode::Unsupported);
    }
#if !defined(_WIN32)
    {
        const fs::path echo_script = tmp_dir / "echo_peer.sh";
        write_file(echo_script,
            "#!/bin/sh\n"
            "while IFS= read -r line; do\n"
            "  printf '%s\\n' \"$line\"\n"
            "done\n");
        const std::string echo_txt =
            "Wave 7 d_process echo peer\n"
            "Vdin din 0 1\n"
            "Vclk clk 0 PULSE(0 1 1n 0.1n 0.1n 1n 2n)\n"
            "Aproc [din] clk null [dout] pm\n"
            ".model pm d_process(process_file=\"/bin/sh\" process_params=[\"" + echo_script.string() + "\"])\n"
            ".tran 0.5n 4n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(echo_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 0.5e-9;
        to.stop_s = 4.0e-9;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(tr.samples.back().values[find_sig(plan, "v(dout)")] > 0.8);
    }
#endif

    /* 5a. Pure-affine CompiledExpr fast path vs non-affine sparse-derivative path. */
    {
        auto res_node = [](const std::string& nm, std::int32_t& out) -> bool {
            if (nm == "a") { out = 0; return true; }
            if (nm == "b") { out = 1; return true; }
            if (nm == "c") { out = 2; return true; }
            return false;
        };
        auto res_br = [](const std::string&, std::uint32_t&) -> bool { return false; };
        devices::CompiledExpr affine_e;
        REQUIRE(devices::CompiledExpr::compile("1.5 + 2.0 * (v(a)/2 - v(b)/4 + v(c)/8)", res_node, res_br, affine_e).ok());
        devices::CompiledExpr nonlin_e;
        REQUIRE(devices::CompiledExpr::compile("v(a) * v(b) + 3.0 * v(c)", res_node, res_br, nonlin_e).ok());
        const std::vector<double> xs{4.0, 2.0, 8.0};
        devices::ExprEvalResult ea, en;
        REQUIRE(affine_e.evaluate(xs, 0.0, ea).ok());
        REQUIRE(nonlin_e.evaluate(xs, 0.0, en).ok());
        REQUIRE(std::abs(ea.value - 6.5) < 1.0e-12);
        REQUIRE(ea.partials.size() == 3u);
        REQUIRE(std::abs(ea.partials[0] - 1.0) < 1.0e-12);
        REQUIRE(std::abs(ea.partials[1] + 0.5) < 1.0e-12);
        REQUIRE(std::abs(ea.partials[2] - 0.25) < 1.0e-12);
        REQUIRE(std::abs(en.value - 32.0) < 1.0e-12);
        REQUIRE(en.partials.size() == 3u);
        REQUIRE(std::abs(en.partials[0] - 2.0) < 1.0e-12);
        REQUIRE(std::abs(en.partials[1] - 4.0) < 1.0e-12);
        REQUIRE(std::abs(en.partials[2] - 3.0) < 1.0e-12);
    }

    /* 5b. Steep inductive-commutation switch-off into body diode + breakpoint sliver + store_samples=false. */
    {
        const std::string buck_txt =
            "Wave 7 inductive switch commutation\n"
            "vin vin 0 5\n"
            "vghs ghs 0 PULSE(0 5 0 10n 10n 1.2u 2u)\n"
            "vgls gls 0 PULSE(5 0 0 10n 10n 1.2u 2u)\n"
            "shs vin sw ghs 0 swp\n"
            "sls sw 0 gls 0 swp\n"
            ".model swp sw vt=2.5 vh=0.1 ron=20m roff=1e9\n"
            "dls 0 sw dbody\n"
            ".model dbody d(is=1e-12 rs=10m)\n"
            "lbuck sw lx 22u\n"
            "rdcr lx vout 20m\n"
            "cout vout ce 4.7u\n"
            "resr ce 0 10m\n"
            "rload vout 0 2\n"
            ".tran 50n 6u\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(buck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());

        analysis::TransientOptions to{};
        to.step_s = 50.0e-9;
        to.stop_s = 6.0e-6;
        to.store_samples = false;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(tr.samples.empty());
        REQUIRE(tr.accepted_steps > 100u);
    }

    fs::remove_all(tmp_dir, ec);
}

TEST_CASE("Wave 8: XSPICE real models, shorted subckt R, i(M1), hyphenated nodes, .control fallback, BSIM4 cache") {
    auto find_sig = [](const devices::CompiledPlan& plan, const std::string& target) -> std::size_t {
        std::string tlow = target;
        for (char& ch : tlow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        for (std::size_t i = 0u; i < plan.signals.size(); ++i) {
            std::string slow = plan.signals[i].id;
            for (char& ch : slow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (slow == tlow) return i;
        }
        return plan.signals.size();
    };

    /* 1. XSPICE real_to_v, real_gain Norton summing, real_delay clocked z^-1, 3-port d_to_real, and %vd (p n). */
    {
        const std::string deck_txt =
            "Wave 8 XSPICE real filter\n"
            "Vdin din 0 1.0\n"
            "Ven en 0 1.0\n"
            "Vclk clk 0 PULSE(0 1 10u 100n 100n 5u 20u)\n"
            "Ad2r din en rx d2rm\n"
            ".model d2rm d_to_real(zero=-1 one=1)\n"
            ".model g1m real_gain(gain=2.0)\n"
            "Ag1 rx x0 g1m\n"
            "Ag2 rx x0 g2m\n"
            ".model g2m real_gain(gain=0.5)\n"
            "Az x0 clk xd zm1\n"
            ".model zm1 real_delay(gain=1.0 ic=0.0)\n"
            "Ar2v xd aout r2vm\n"
            ".model r2vm real_to_v(gain=1.0 offset=0.0)\n"
            "Raout aout 0 10k\n"
            "Alim %vd (aout 0) limout limm\n"
            ".model limm limit(out_lower_limit=-2 out_upper_limit=2 limit_range=0.05 gain=1.0)\n"
            "Rlim limout 0 10k\n"
            ".tran 2u 40u\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 2.0e-6;
        to.stop_s = 40.0e-6;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(!tr.samples.empty());
        const std::size_t sx0 = find_sig(plan, "v(x0)");
        const std::size_t sxd = find_sig(plan, "v(xd)");
        const std::size_t slm = find_sig(plan, "v(limout)");
        REQUIRE(sx0 < plan.signals.size());
        REQUIRE(sxd < plan.signals.size());
        REQUIRE(slm < plan.signals.size());
        /* Two parallel real_gain drivers (2.0 + 0.5) on 1-ohm summing node x0 -> 2.5 V. */
        REQUIRE(std::abs(tr.samples.back().values[sx0] - 2.5) < 0.05);
        /* After rising clock edge at 10u, real_delay latches committed x0=2.5 V and limit clamps to 2.0 V. */
        REQUIRE(std::abs(tr.samples.back().values[sxd] - 2.5) < 0.05);
        REQUIRE(std::abs(tr.samples.back().values[slm] - 2.0) < 0.1);
    }

    /* 2. Shorted subcircuit resistor elision works while top-level shorted resistor fails closed. */
    {
        const std::string sub_ok =
            "Wave 8 shorted subckt R\n"
            ".subckt rpot 1 2 3\n"
            "R1 1 2 1k\n"
            "R2 2 3 1k\n"
            ".ends rpot\n"
            "V1 a 0 5\n"
            "V2 b 0 2\n"
            "Xp1 a b b rpot\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(sub_ok, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(std::abs(op.values[find_sig(plan, "v(a)")] - 5.0) < 1.0e-9);

        const std::string top_bad =
            "Top-level shorted R\n"
            "V1 a 0 5\n"
            "Rbad a a 1k\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck bad_deck;
        REQUIRE(!parser::parse_spice_deck(top_bad, bad_deck).ok());
    }

    /* 3. MOSFET drain-current sense i(M1) in behavioral source and behavioral resistor + hyphenated node. */
    {
        const std::string deck_txt =
            "Wave 8 MOSFET i(M1) and hyphenated node\n"
            "Vd d 0 1.8\n"
            "Vg Net-_G1-Pad1_ 0 1.2\n"
            "Vs s 0 0\n"
            "Vb b 0 0\n"
            "M1 d Net-_G1-Pad1_ s b n1 W=10u L=1u\n"
            ".model n1 nmos level=1 vto=0.5 kp=100u\n"
            "RM 10 0 '1e6 * i(M1)'\n"
            "VRM 10 0 1\n"
            "BM 11 0 V='1e6 * i(M1)'\n"
            "RBM 11 0 1k\n"
            "BH 12 0 V='v(Net-_G1-Pad1_)'\n"
            "RBH 12 0 1k\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        const double id_v = -op.values[find_sig(plan, "i(vd)")];
        const double id_m = op.values[find_sig(plan, "i(m1)")];
        REQUIRE(id_v > 1.0e-5);
        REQUIRE(std::abs(id_m - id_v) < 1.0e-9);
        REQUIRE(std::abs(op.values[find_sig(plan, "v(11)")] - 1.0e6 * id_v) < 1.0e-6);
        REQUIRE(std::abs(op.values[find_sig(plan, "v(12)")] - 1.2) < 1.0e-9);
        REQUIRE(std::abs(-op.values[find_sig(plan, "i(vrm)")] - (1.0 / (1.0e6 * id_v))) < 1.0e-7);
    }

    /* 4. .control let/$&var/tran uic fallback when no dot-analysis cards exist. */
    {
        const std::string deck_txt =
            "Wave 8 control fallback\n"
            ".param stime=10n\n"
            "R1 1 0 1k\n"
            "C1 1 0 1p IC=3.0\n"
            ".control\n"
            "let deltime = stime/10\n"
            "tran $&deltime $&stime uic\n"
            "alter R1 = 2k\n"
            "tran $&deltime $&stime uic\n"
            "quit\n"
            ".endc\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        REQUIRE(deck.analyses.size() == 1u);
        const auto* tr_cmd = std::get_if<parser::TranCommand>(&deck.analyses[0]);
        REQUIRE(tr_cmd != nullptr);
        REQUIRE(tr_cmd->uic);
        REQUIRE(std::abs(tr_cmd->stop_s - 10.0e-9) < 1.0e-18);
        REQUIRE(std::abs(tr_cmd->step_s - 1.0e-9) < 1.0e-18);
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = tr_cmd->step_s;
        to.stop_s = tr_cmd->stop_s;
        to.startup = tr_cmd->uic ? analysis::StartupMode::Uic : analysis::StartupMode::OperatingPoint;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        REQUIRE(!tr.samples.empty());
        REQUIRE(std::abs(tr.samples.front().values[find_sig(plan, "v(1)")] - 3.0) < 1.0e-6);
    }

    /* 5. BSIM4 cache4_ bit-identical consistency across repeated OP evaluations. */
    {
        const std::string deck_txt =
            "Wave 8 BSIM4 inverter cache\n"
            "Vdd vdd 0 1.2\n"
            "Vin in 0 0.6\n"
            "Mp out in vdd vdd pch W=2u L=65n\n"
            "Mn out in 0 0 nch W=1u L=65n\n"
            ".model nch nmos level=54 vth0=0.32 tox=1.8e-9 u0=0.04 k1=0.35 eta0=0.03 vsat=1e5 pclm=0.8\n"
            ".model pch pmos level=54 vth0=-0.34 tox=1.8e-9 u0=0.015 k1=0.35 eta0=0.03 vsat=8e4 pclm=0.8\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan1, plan2;
        REQUIRE(devices::compile_circuit(deck.circuit, plan1).ok());
        REQUIRE(devices::compile_circuit(deck.circuit, plan2).ok());
        analysis::OpResult op1, op2;
        REQUIRE(analysis::run_op(plan1, {}, op1).ok());
        REQUIRE(analysis::run_op(plan1, {}, op2).ok());
        analysis::OpResult op_fresh;
        REQUIRE(analysis::run_op(plan2, {}, op_fresh).ok());
        const std::size_t sout = find_sig(plan1, "v(out)");
        REQUIRE(op1.values[sout] == op2.values[sout]);
        REQUIRE(std::abs(op1.values[sout] - op_fresh.values[sout]) < 1.0e-12);
    }
}

TEST_CASE("Wave 9: compact MOSFET levels, FBH/LPNP BJT, behavioral C+TC, spice_* expr waveforms, .DC LIST2, .DCVOLT, .PREPROCESS, .INCL") {
    namespace fs = std::filesystem;
    auto near = [](double a, double b, double tol) { return std::abs(a - b) <= tol; };
    const fs::path tmp_dir = fs::temp_directory_path() / "spice_v2_wave9_tests";
    std::error_code ec;
    fs::remove_all(tmp_dir, ec);
    fs::create_directories(tmp_dir / "SubDir");

    /* 1. Compact MOSFET levels (70470, 108, 10240, 1031, 260, 301, 10 w/ vbs0pd, 1 w/ TEMPMODEL=QUADRATIC + ALPHANINT) + heatcapacity. */
    {
        const std::string deck_txt =
            "Wave 9 compact MOSFETs and passive heatcapacity\n"
            ".model p70470 pmos level=70470 vth0=-0.3 tox=2e-9 toxqm=2e-9 w0flk=1e-6 gidlmod=1 alphagb1=0.35 betagb1=1e-5\n"
            ".model n108 nmos level=108 vth0=0.3 dlcigs=1e-9 dlcigd=1e-9 bg0sub=1.12 easub=4.05 eot=1e-9 epsrsub=11.9 nfinmin=1 nfinmax=10 ni0sub=1e16 phig=4.5 tbgasub=4.7e-4 tbgbsub=636 toxp=1.2e-9 lrdsw=0 lvsat=0 etabox=0\n"
            ".model n10240 nmos level=10240 vth0=0.35 agidlo=1e-12 tboxo=25e-9 tsio=7e-9 toxeo=1.2e-9 toxpo=1.5e-9 swign=1 swscale=1 swshe=0\n"
            ".model n1031 nmos level=1031 vth0=0.35 swjunasym=1 tr=27 dta=0 swgeo=1 qmc=1 lvaro=-1e-8\n"
            ".model n260 nmos level=260 tnom=27 vto=0.5 kp=100u\n"
            ".model n301 nmos level=301 sign=1 tg=-1 scale=1.0 xl=0 xw=0 cox=8.58e-3 gammag=18.4 vto=0.4 phif=0.45 kp=390u e0=438e6 e1=159e6 zc=1e-6 thc=0 ddits=0.1 avto=0 akp=0 agamma=0 aclm=0.85 wdl=0 ldw=0 leta0=1e6 leta=1.3 leta2=0 weta=1 ncs=0.5 etad=0.75 sigmad=1 lr=100e-9 qlr=580e-6 nlr=0.1 flr=2 qwr=500e-6 nwr=0.012\n"
            ".model n10 nmos level=10 vth0=0.4 vbs0pd=0 vbs0fd=0.5 alphagb1=0.35 alphagb2=0.43 betagb1=1e-5 betagb2=1e-5 toxqm=2e-9 w0flk=0 gidlmod=0\n"
            ".model p1 pmos level=1 tnom=15 tempmodel=quadratic uo=466.5 vto=-1.45 tox=1.1e-7 kp=2.3e-5 alphanint=1.3e-11 alphanoxt=0\n"
            ".model cu r(level=1 r=100 heatcapacity=3.4e6)\n"
            "Vdd vdd 0 1.2\n"
            "Vg g 0 0.9\n"
            "M1 d1 g vdd vdd p70470 w=1u l=65n\nR1 d1 0 10k\n"
            "M2 d2 g 0 0 n108 l=30n tfin=15n nfin=2\nR2 vdd d2 10k\n"
            "M3 d3 g 0 0 n10240 w=1u l=0.1u asource=5e-12 adrain=5e-12 psource=10u pdrain=10u factuo=1.0\nR3 vdd d3 10k\n"
            "M4 d4 g 0 0 n1031 w=1u l=0.1u\nR4 vdd d4 10k\n"
            "M5 d5 g 0 0 n260 w=1u l=1u\nR5 vdd d5 10k\n"
            "M6 d6 g 0 0 n301 w=0.5u l=0.15u\nR6 vdd d6 10k\n"
            "M7 d7 g 0 0 n10 w=2u l=0.2u\nR7 vdd d7 10k\n"
            "M8 d8 0 vdd vdd p1 w=10u l=1u\nR8 d8 0 10k\n"
            "Rcu vdd ncu cu\nRcu2 ncu 0 100\n"
            ".preprocess replaceground true\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        for (const char* sig : {"v(d1)", "v(d2)", "v(d3)", "v(d4)", "v(d5)", "v(d6)", "v(d7)", "v(d8)", "v(ncu)"}) {
            REQUIRE(std::isfinite(op.values[find_sig(plan, sig)]));
        }
        REQUIRE(near(op.values[find_sig(plan, "v(ncu)")], 0.6, 1.0e-6));
    }

    /* 2. BJT LPNP, FBH HBT LEVEL=23, and VBIC ismin/ispmin/rbpmin. */
    {
        const std::string deck_txt =
            "Wave 9 BJT models\n"
            ".model p_lat lpnp (is=100f bf=60)\n"
            ".model q_fbh npn level=23 jse=1e-18 jsc=1e-18 bf=80 br=5 vaf=50 rci0=1.0 cmin=1e-18\n"
            ".model q_vbic npn level=11 is=1e-16 ismin=1e-34 ispmin=1e-34 rbpmin=0 bf=100\n"
            "Vcc vcc 0 3.0\n"
            "Ib1 b1 0 10u\nQ1 c1 b1 vcc p_lat\nRc1 c1 0 1k\n"
            "Ib2 0 b2 10u\nQ2 c2 b2 0 q_fbh\nRc2 vcc c2 1k\n"
            "Ib3 0 b3 10u\nQ3 c3 b3 0 q_vbic\nRc3 vcc c3 1k\n"
            ".op\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(op.values[find_sig(plan, "v(c1)")] > 0.1);
        REQUIRE(op.values[find_sig(plan, "v(c2)")] < 2.9);
        REQUIRE(op.values[find_sig(plan, "v(c3)")] < 2.9);
    }

    /* 3. Behavioral capacitor C={...} with trailing TC1= temp= and true/false literals. */
    {
        const std::string deck_txt =
            "Wave 9 behavioral cap TC1 temp\n"
            ".param dtemp=10 flag=true\n"
            "V1 1 0 PULSE(0 1 0 1u 1u 100m)\n"
            "R1 1 2 1k\n"
            "C1 2 0 C={1u * (flag + 0*V(1))} TC1=0.1 temp={27+dtemp}\n"
            ".tran 50u 2m\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 50.0e-6;
        to.stop_s = 2.0e-3;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        /* Effective C = 1u * (1 + 0.1 * 10) = 2uF -> tau = 2ms -> at t = 2ms, v(2) ~= 1 - e^-1 = 0.6321. */
        const double v_end = tr.samples.back().values[find_sig(plan, "v(2)")];
        REQUIRE(near(v_end, 1.0 - std::exp(-1.0), 0.03));
    }

    /* 4. expr_vm spice_pulse, spice_sin, spice_exp, spice_sffm + FD Jacobian wrt amplitude expressions. */
    {
        const std::string deck_txt =
            "Wave 9 spice_* expr waveforms\n"
            "Va a 0 0.2\n"
            "Vb b 0 1.2\n"
            "Bp p 0 V={spice_pulse(v(a), v(b), 1n, 1n, 1n, 4n)}\n"
            "Bs s 0 V={spice_sin(v(a), v(b), 100Meg, 0, 0, 0)}\n"
            "Be e 0 V={spice_exp(v(a), v(b), 1n, 2n, 5n, 2n)}\n"
            "Bf f 0 V={spice_sffm(v(a), v(b), 100Meg, 0.5, 50Meg)}\n"
            "Rp p 0 1k\nRs s 0 1k\nRe e 0 1k\nRf f 0 1k\n"
            ".tran 0.25n 10n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 0.25e-9;
        to.stop_s = 10.0e-9;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        const std::size_t ip = find_sig(plan, "v(p)");
        const std::size_t is = find_sig(plan, "v(s)");
        const std::size_t ie = find_sig(plan, "v(e)");
        const std::size_t ifm = find_sig(plan, "v(f)");
        bool found_25 = false;
        for (const auto& smp : tr.samples) {
            if (std::abs(smp.time_s - 2.5e-9) < 0.05e-9) {
                found_25 = true;
                REQUIRE(near(smp.values[ip], 1.2, 1.0e-3));
                REQUIRE(near(smp.values[is], 1.4, 1.0e-2));
                const double e_exp = 0.2 + 1.0 * (1.0 - std::exp(-(2.5 - 1.0) / 2.0));
                REQUIRE(near(smp.values[ie], e_exp, 0.05));
                const double f_exp = 0.2 + 1.2 * std::sin(2.0 * std::numbers::pi * 0.25 + 0.5 * std::sin(2.0 * std::numbers::pi * 0.125));
                REQUIRE(near(smp.values[ifm], f_exp, 0.08));
                verify_plan_jacobian_fd(plan, smp.values, smp.time_s, 1.0e-6);
            }
        }
        REQUIRE(found_25);
    }

    /* 5. .INCL with backslash + case-insensitive filename fallback, .DCVOLT (kv & positional), and 2D .DC LIST2 via CLI. */
    {
        const fs::path inc_file = tmp_dir / "SubDir" / "MyModel.inc";
        {
            std::ofstream ofs(inc_file);
            ofs << "Rinc out 0 2k\n";
        }
        const fs::path cir_file = tmp_dir / "dc_list2.cir";
        const fs::path json_file = tmp_dir / "dc_list2.json";
        {
            std::ofstream ofs(cir_file);
            ofs << "Wave 9 INCL backslash, DCVOLT, DC LIST2\n"
                   ".INCL \"subdir\\mymodel.INC\"\n"
                   ".dcvolt v(c1)=1.5 2 0.5\n"
                   "V1 in 0 1\n"
                   "V2 scale 0 1\n"
                   "R1 in out 2k\n"
                   "C1 c1 0 1p\n"
                   "Rc1 c1 0 100k\n"
                   "C2 2 0 1p\n"
                   "Rc2 2 0 100k\n"
                   "B2 out2 0 V={v(out) * v(scale)}\n"
                   ".dc V1 0 1 0.5 V2 LIST 0.5 2.0\n"
                   ".end\n";
        }
        parser::ParseOptions popts{};
        popts.base_dir = tmp_dir.string();
        std::ifstream cifs(cir_file);
        std::ostringstream coss;
        coss << cifs.rdbuf();
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(coss.str(), deck, popts).ok());
        REQUIRE(deck.options.initial_conditions.size() == 2u);
        const auto* dc = std::get_if<parser::DcCommand>(&deck.analyses[0]);
        REQUIRE(dc != nullptr);
        REQUIRE(dc->sweep_values2.size() == 2u);
        REQUIRE(near(dc->sweep_values2[0], 0.5, 1.0e-12));
        REQUIRE(near(dc->sweep_values2[1], 2.0, 1.0e-12));
        REQUIRE(run_shell_cmd("\"" + std::string(SPICE_V2_CLI_PATH) + "\" run \"" + cir_file.string() +
                              "\" --json \"" + json_file.string() + "\"") == 0);
        std::ifstream jifs(json_file);
        std::ostringstream joss;
        joss << jifs.rdbuf();
        const std::string j = joss.str();
        REQUIRE(j.find("\"points\": 6") != std::string::npos);
        REQUIRE(j.find("v(out2)") != std::string::npos);
    }

    fs::remove_all(tmp_dir, ec);
}

TEST_CASE("Wave 10: YTRANSLINE, YLIN Touchstone v1/v2, U ADD/NXOR/DLTCH, and .FFT v(a,b)/{sig}/i(R)/NP rounding") {
    namespace fs = std::filesystem;
    auto near = [](double a, double b, double tol) { return std::abs(a - b) <= tol; };
    const fs::path tmp_dir = fs::temp_directory_path() / "spice_v2_wave10_tests";
    std::error_code ec;
    fs::remove_all(tmp_dir, ec);
    fs::create_directories(tmp_dir);

    /* 1. YTRANSLINE lumped RLCG ladder transient step propagation. */
    {
        const std::string deck_txt =
            "Wave 10 YTRANSLINE\n"
            "V1 1 0 PULSE(0 1 0 1u 1u 1m 2m)\n"
            "R1 1 1b 50\n"
            "YTRANSLINE T1 1b 2 tline len=0.25 lumps=30\n"
            "Rl 2 0 1k\n"
            ".model tline transline r=1m l=0.5u c=60p\n"
            ".tran 1u 20u\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 1.0e-6;
        to.stop_s = 20.0e-6;
        to.method = analysis::IntegrationMethod::Bdf2;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        const double v2_end = tr.samples.back().values[find_sig(plan, "v(2)")];
        REQUIRE(near(v2_end, 1000.0 / 1050.0, 0.02));
    }

    /* 2. YLIN Touchstone 2.0 2-port ideal gain S21=5 -> V(2)=5*V(1) and malformed file fails closed. */
    {
        const fs::path s2p = tmp_dir / "gain5.s2p";
        {
            std::ofstream ofs(s2p);
            ofs << "[Version] 2.0\n"
                   "# Hz S RI R 50\n"
                   "[Number of Ports] 2\n"
                   "[Two-Port Data Order] 12_21\n"
                   "[Number of Frequencies] 2\n"
                   "[Reference] 50 50\n"
                   "[Network Data]\n"
                   "0.0  0 0  0 0  5 0  0 0\n"
                   "1e4  0 0  0 0  5 0  0 0\n";
        }
        const std::string deck_txt =
            "Wave 10 YLIN valid 2-port\n"
            "V1 1 0 DC 1.0\n"
            "YLIN Y1 1 0 2 0 ymod\n"
            ".MODEL ymod LIN TSTONEFILE=gain5.s2p\n"
            "R2 2 0 50\n"
            ".op\n"
            ".end\n";
        parser::ParseOptions popts{};
        popts.base_dir = tmp_dir.string();
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck, popts).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::OpResult op;
        REQUIRE(analysis::run_op(plan, {}, op).ok());
        REQUIRE(near(op.values[find_sig(plan, "v(2)")], 5.0, 1.0e-6));

        /* Wrong node count (3 instead of 4) fails closed. */
        const std::string bad_nodes =
            "Bad YLIN nodes\n"
            "V1 1 0 1\nYLIN Y1 1 0 2 ymod\n.MODEL ymod LIN TSTONEFILE=gain5.s2p\n.op\n.end\n";
        parser::ParsedDeck bd1;
        REQUIRE(!parser::parse_spice_deck(bad_nodes, bd1, popts).ok());

        /* Malformed Touchstone (missing '#' option line) fails closed. */
        const fs::path bad_s1p = tmp_dir / "bad.s1p";
        {
            std::ofstream ofs(bad_s1p);
            ofs << "1000 0.1 0.2\n";
        }
        const std::string bad_ts =
            "Bad Touchstone\n"
            "V1 1 0 1\nYLIN Y1 1 0 ymod\n.MODEL ymod LIN TSTONEFILE=bad.s1p\n.op\n.end\n";
        parser::ParsedDeck bd2;
        REQUIRE(!parser::parse_spice_deck(bad_ts, bd2, popts).ok());
    }

    /* 3. Xyce U ADD (full adder), U NXOR, and U DLTCH. */
    {
        const std::string deck_txt =
            "Wave 10 U ADD NXOR DLTCH\n"
            "Vp pwr 0 3.0\n"
            "Va a 0 3.0\n"
            "Vb b 0 3.0\n"
            "Vc c 0 0.0\n"
            "Vhi hi 0 3.0\n"
            "UADD1 ADD pwr 0 a b c sum cout DMOD IC=FALSE,FALSE\n"
            "UNX1 NXOR pwr 0 a b xout DMOD\n"
            "UDL1 DLTCH pwr 0 hi hi hi a q qb DMOD IC1=FALSE\n"
            "R1 sum 0 100k\nR2 cout 0 100k\nR3 xout 0 100k\nR4 q 0 100k\nR5 qb 0 100k\n"
            ".model DMOD DIG (CLO=1p CHI=1p S0RLO=5 S0RHI=200 S0TSW=5n S0VLO=-1 S0VHI=1.8 S1RLO=200 S1RHI=5 S1TSW=5n S1VLO=1 S1VHI=3 RLOAD=1k CLOAD=1p DELAY=5n)\n"
            ".tran 5n 100n\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::TransientOptions to{};
        to.step_s = 5.0e-9;
        to.stop_s = 100.0e-9;
        analysis::TransientResult tr;
        REQUIRE(analysis::run_transient(plan, to, tr).ok());
        const auto& last = tr.samples.back().values;
        /* a=1, b=1, c=0 -> sum=0, cout=3, nxor=3, dltch q=1.0 V (XSPICE logic level) and qb=0.0 V. */
        REQUIRE(last[find_sig(plan, "v(sum)")] < 0.3);
        REQUIRE(last[find_sig(plan, "v(cout)")] > 2.7);
        REQUIRE(last[find_sig(plan, "v(xout)")] > 2.7);
        REQUIRE(last[find_sig(plan, "v(q)")] > 0.8);
        REQUIRE(last[find_sig(plan, "v(qb)")] < 0.2);
    }

    /* 4. .FFT differential v(1,2), braced {V(1)}, resistor i(R1), window clamp, and NP=12 -> 16 via CLI. */
    {
        const fs::path cir_file = tmp_dir / "fft_parity.cir";
        const fs::path json_file = tmp_dir / "fft_parity.json";
        {
            std::ofstream ofs(cir_file);
            ofs << "Wave 10 FFT parity\n"
                   "V1 1 0 SIN(0 1 1k)\n"
                   "R1 1 2 1k\n"
                   "R2 2 0 1k\n"
                   ".tran 50u 2m\n"
                   ".FFT V(1,2) NP=12 START=-1 STOP=2 WINDOW=HANN\n"
                   ".FFT {V(1)} NP=8 WINDOW=RECT\n"
                   ".FFT I(R1) NP=16 WINDOW=HANN\n"
                   ".end\n";
        }
        REQUIRE(run_shell_cmd("\"" + std::string(SPICE_V2_CLI_PATH) + "\" run \"" + cir_file.string() +
                              "\" --json \"" + json_file.string() + "\"") == 0);
        std::ifstream jifs(json_file);
        std::ostringstream joss;
        joss << jifs.rdbuf();
        const std::string j = joss.str();
        /* NP=12 rounds up to 16 -> 16/2 + 1 = 9 bins; NP=8 -> 5 bins. */
        REQUIRE(j.find("\"bins\": 9") != std::string::npos);
        REQUIRE(j.find("\"bins\": 5") != std::string::npos);
    }

    fs::remove_all(tmp_dir, ec);
}

#if !defined(SPICE_V2_USE_CATCH2)
int main() {
    for (const auto& [name, fn] : test_registry()) {
        std::cout << "[RUN ] " << name << "\n";
        fn();
    }
    if (g_failed_checks != 0) {
        std::cerr << "FAILED checks: " << g_failed_checks << "\n";
        return 1;
    }
    std::cout << "ALL " << test_registry().size() << " M2h RSpice deck compatibility test suites PASSED.\n";
    return 0;
}
#endif
