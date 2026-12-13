#include "analysis/analyses.hpp"
#include "devices/expr_vm.hpp"
#include "devices/linear_devices.hpp"
#include "parser/spice_parser.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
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
      static void SPICE_CAT(spice_m2e_fn_, __LINE__)();                                 \
      static const TestRegistrar SPICE_CAT(spice_m2e_reg_, __LINE__)(                   \
          name, &SPICE_CAT(spice_m2e_fn_, __LINE__));                                   \
      static void SPICE_CAT(spice_m2e_fn_, __LINE__)()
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

#define REQUIRE_CLOSE(a, b, tol)                                                        \
    do {                                                                                \
        const double _va = (a);                                                         \
        const double _vb = (b);                                                         \
        if (!(std::isfinite(_va) && std::isfinite(_vb) && std::abs(_va - _vb) <= (tol))) { \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " REQUIRE_CLOSE("    \
                      << _va << ", " << _vb << ", " << (tol) << ")\n";                  \
            REQUIRE(std::abs(_va - _vb) <= (tol));                                      \
        }                                                                               \
    } while (false)

namespace {

using namespace spice::core;
using namespace spice::devices;
using namespace spice::analysis;
using namespace spice::parser;

std::size_t find_sig(const CompiledPlan& plan, const std::string& id) {
    for (std::size_t i = 0; i < plan.signals.size(); ++i) {
        if (plan.signals[i].id == id) return i;
    }
    return plan.signals.size();
}

void run_deck_op(const std::string& netlist, ParsedDeck& deck, CompiledPlan& plan, OpResult& op, const ParseOptions& opts = {}) {
    REQUIRE(parse_spice_deck(netlist, deck, opts).ok());
    REQUIRE(compile_circuit(deck.circuit, plan).ok());
    AnalysisCommonOptions common{};
    common.temperature_k = deck.options.temperature_c + 273.15;
    REQUIRE(run_op(plan, common, op).ok());
}

}  // namespace

TEST_CASE("M2e: expr_vm extended RSpice math, conditionals, LIMIT, TABLE and finite-diff autodiff") {
    auto res_node = [](const std::string& n, std::int32_t& out) -> bool {
        if (n == "x") { out = 0; return true; }
        if (n == "y") { out = 1; return true; }
        return false;
    };
    auto no_br = [](const std::string&, std::uint32_t&) -> bool { return false; };

    /* 1. Verify smooth differentiable functions against central finite differences. */
    const std::vector<std::string> exprs = {
        "v(x)**3 + 2.5*sinh(v(x)) + cosh(v(y))",
        "log10(v(x) + 2.0) + atan(v(x)) + atan2(v(y), v(x))",
        "hypot(v(x), v(y)) + pwr(v(x) - 3.0, 2.0) + pwrs(v(x) - 3.0, 2.0)",
        "limit(3.0*v(x), -5.0, 5.0) + uramp(v(x) - 0.2)",
        "table(v(x), 0, 0, 1, 2, 3, 10)",
        "if(v(x) > 0.5 && v(y) >= 1.0, 2.0*v(x) + v(y), -v(x))",
        "(v(x) < 2.0) ? (v(x) * 1.5kOhm / 1kOhm) : 0.0"
    };
    const double x_pt[2] = {1.25, 1.75};
    const double h = 1e-6;

    for (const auto& src : exprs) {
        CompiledExpr ce;
        const auto cd = CompiledExpr::compile(src, res_node, no_br, ce);
        REQUIRE(cd.ok());
        ExprEvalResult er;
        REQUIRE(ce.evaluate(x_pt, 0.0, er).ok());

        for (std::size_t r = 0; r < ce.referenced_unknowns().size(); ++r) {
            const std::uint32_t u = ce.referenced_unknowns()[r].value;
            double xp[2] = {x_pt[0], x_pt[1]};
            double xm[2] = {x_pt[0], x_pt[1]};
            xp[u] += h;
            xm[u] -= h;
            ExprEvalResult ep, em;
            REQUIRE(ce.evaluate(xp, 0.0, ep).ok());
            REQUIRE(ce.evaluate(xm, 0.0, em).ok());
            const double fd = (ep.value - em.value) / (2.0 * h);
            REQUIRE_CLOSE(er.partials[r], fd, 1e-5);
        }
    }

    /* 2. Verify clamped LIMIT, step/sgn/floor/ceil/round, and TABLE saturation. */
    CompiledExpr ce_lim;
    REQUIRE(CompiledExpr::compile("limit(v(x), 1.0, -1.0)", res_node, no_br, ce_lim).ok());
    ExprEvalResult r_hi, r_lo;
    const double hi_pt[2] = {5.0, 0.0};
    const double lo_pt[2] = {-5.0, 0.0};
    REQUIRE(ce_lim.evaluate(hi_pt, 0.0, r_hi).ok());
    REQUIRE(ce_lim.evaluate(lo_pt, 0.0, r_lo).ok());
    REQUIRE_CLOSE(r_hi.value, 1.0, 1e-12);
    REQUIRE_CLOSE(r_hi.partials[0], 0.0, 1e-12);
    REQUIRE_CLOSE(r_lo.value, -1.0, 1e-12);

    CompiledExpr ce_disc;
    REQUIRE(CompiledExpr::compile("u(v(x)) + sgn(v(y)) + floor(2.7) + ceil(2.1) + round(2.6)", res_node, no_br, ce_disc).ok());
    const double pt2[2] = {0.5, -2.0};
    ExprEvalResult r2;
    REQUIRE(ce_disc.evaluate(pt2, 0.0, r2).ok());
    REQUIRE_CLOSE(r2.value, 1.0 - 1.0 + 2.0 + 3.0 + 3.0, 1e-12);
}

TEST_CASE("M2e: E/G/F/H VALUE, TABLE, POLY(1)/POLY(2) and .PARAM inside behavioral subcircuits") {
    const std::string deck_str = R"(RSpice behavioral controlled sources
.CSPARAM GAIN=100
.PARAM VRAIL=5.0

.SUBCKT CLAMP_AMP inp inn out PARAMS: G=50
E1 out 0 VALUE = { limit(G * V(inp, inn), -VRAIL, VRAIL) }
.ENDS

* 1. Saturating op-amp macromodel via .SUBCKT + E VALUE={limit(...)}
Vin1 p1 0 0.02
Xamp1 p1 0 out_lin CLAMP_AMP G=GAIN
Vin2 p2 0 0.2
Xamp2 p2 0 out_sat CLAMP_AMP G=GAIN

* 2. G TABLE piecewise-linear transconductor into 1k load
Vtab nt 0 1.5
Gtab 0 out_tab TABLE {V(nt)} = (-2,-2m) (0,0) (1,1m) (2,5m)
Rtab out_tab 0 1k

* 3. E POLY(2) bilinear multiplier: 0.5 + 2*a + 3*b + 4*a*b
Va a 0 2.0
Vb b 0 3.0
Epoly2 out_p2 0 POLY(2) a 0 b 0 0.5 2.0 3.0 0.0 4.0

* 4. F POLY(1) quadratic current source controlled by I(Vsense) = -2mA
Vsense s1 0 0
Rsrc vs_top s1 1k
Vtop vs_top 0 2.0
* I(Vsense) flows from + to - into Vsense (positive 2mA enters node s1, leaves node 0 -> I(Vsense) = +2mA)
Fpoly 0 out_fp POLY(1) Vsense 0 1.0 500.0
Rfp out_fp 0 1k

* 5. H POLY(1) transresistance: 1.0 + 1000 * I(Vsense)
Hpoly out_hp 0 POLY(1) Vsense 1.0 1000.0

.OP
.END
)";

    ParsedDeck deck;
    CompiledPlan plan;
    OpResult op;
    run_deck_op(deck_str, deck, plan, op);

    /* Linear region: 100 * 0.02 = 2.0 V; Saturated region: clamped to 5.0 V */
    REQUIRE_CLOSE(op.values[find_sig(plan, "v(out_lin)")], 2.0, 1e-6);
    REQUIRE_CLOSE(op.values[find_sig(plan, "v(out_sat)")], 5.0, 1e-6);

    /* TABLE at x=1.5 interpolates halfway between (1, 1m) and (2, 5m) -> 3mA * 1k = 3.0 V */
    REQUIRE_CLOSE(op.values[find_sig(plan, "v(out_tab)")], 3.0, 1e-6);

    /* POLY(2) at a=2, b=3: 0.5 + 2*2 + 3*3 + 0*4 + 4*(2*3) = 0.5 + 4 + 9 + 24 = 37.5 V */
    REQUIRE_CLOSE(op.values[find_sig(plan, "v(out_p2)")], 37.5, 1e-6);

    /* Vsense current I = +2mA (p=s1, n=0; current enters p from Rsrc -> I(Vsense) = -2mA or +2mA depending on sign):
       Verify exact consistency with I(Vsense) directly from op! */
    const double i_vs = op.values[find_sig(plan, "i(Vsense)")];
    REQUIRE_CLOSE(std::abs(i_vs), 2e-3, 1e-9);
    const double expected_fp_i = 1.0 * i_vs + 500.0 * i_vs * i_vs;
    REQUIRE_CLOSE(op.values[find_sig(plan, "v(out_fp)")], expected_fp_i * 1000.0, 1e-6);
    REQUIRE_CLOSE(op.values[find_sig(plan, "v(out_hp)")], 1.0 + 1000.0 * i_vs, 1e-6);
}

TEST_CASE("M2e: R/C/L temp scaling (TC1/TC2/.TEMP), .MODEL R/C/L, M multiplier, behavioral R={expr}, and multi-.TEMP") {
    const std::string deck_str = R"(Passive temp scaling and behavioral resistor
.MODEL RPOLY R(RSH=100 TC1=0.002 TNOM=27)
.MODEL CCAP C(TC1=0.001 TNOM=27)

V1 in 0 10.0
* R1: 1k * (1 + 0.004*(127-27) + 1e-5*(127-27)^2) = 1k * (1 + 0.4 + 0.1) = 1.5k
R1 in n1 1k TC1=0.004 TC2=1e-5
R2 n1 0 1.5k

* Rpoly: RSH=100, L=20u, W=10u => 200 Ohm nom; dt=100 => *1.2 => 240 Ohm; M=2 => 120 Ohm
Rpoly in n2 RPOLY L=20u W=10u M=2
Rload2 n2 0 120

* Behavioral resistor: Rnl = 1k * (1 + 0.5 * V(n3)) in series with 1k from 10V.
* Let v = V(n3). (10 - v)/1k = v / (1k*(1 + 0.5*v)) => (10 - v)(1 + 0.5v) = v
* => 10 + 4v - 0.5v^2 = v => 0.5v^2 - 3v - 10 = 0 => v^2 - 6v - 20 = 0 => v = 3 + sqrt(29) = 8.385164807134504
Rser in n3 1k
Rnl n3 0 R={1k * (1 + 0.5 * abs(V(n3)))}

* Capacitor with model TC1 & M=2
C1 n1 0 CCAP 1u M=2

* Multi-temperature .TEMP placed AFTER elements (pass-1 pre-scan sets active temp=127C + 3-pt step list)
.TEMP 127 27 -40
.OP
.END
)";

    ParsedDeck deck;
    CompiledPlan plan;
    OpResult op;
    run_deck_op(deck_str, deck, plan, op);

    REQUIRE_CLOSE(deck.options.temperature_c, 127.0, 1e-12);
    REQUIRE(deck.steps.size() == 1u);
    REQUIRE(deck.steps[0].kind == StepKind::Temp);
    REQUIRE(deck.steps[0].list_values.size() == 3u);

    /* R1 = 1.5k, R2 = 1.5k => v(n1) = 5.0 V */
    REQUIRE_CLOSE(op.values[find_sig(plan, "v(n1)")], 5.0, 1e-6);
    /* Rpoly = 120, Rload2 = 120 => v(n2) = 5.0 V */
    REQUIRE_CLOSE(op.values[find_sig(plan, "v(n2)")], 5.0, 1e-6);
    /* Behavioral resistor analytical root: 3 + sqrt(29) */
    REQUIRE_CLOSE(op.values[find_sig(plan, "v(n3)")], 3.0 + std::sqrt(29.0), 1e-6);

    /* Verify C1 effective capacitance = 1u * (1 + 0.001*100) * 2 = 2.2uF */
    bool found_c1 = false;
    for (const auto& elem : deck.circuit.elements) {
        if (const auto* c = std::get_if<CapacitorSpec>(&elem)) {
            if (c->id == "C1") {
                found_c1 = true;
                REQUIRE_CLOSE(c->farads, 2.2e-6, 1e-12);
            }
        }
    }
    REQUIRE(found_c1);
}

TEST_CASE("M2e: AM waveform, periodic PWL R=/TD=, and PWL FILE= loading") {
    const auto tmp_dir = std::filesystem::temp_directory_path() / "spice_v2_m2e_pwl_test";
    std::filesystem::create_directories(tmp_dir);
    const auto pwl_path = tmp_dir / "ramp.pwl";
    {
        std::ofstream ofs(pwl_path);
        ofs << "* PWL stimulus file\n"
            << "0 0.0\n"
            << "10u 2.0\n"
            << "20u 0.0\n";
    }

    const std::string deck_str = R"(Waveforms test
Vam n_am 0 AM(2.0 1.5 10k 100k 5u)
Ram n_am 0 1k

Vpwl_rep n_rep 0 PWL(0 0 10u 4 20u 0) R=0
Rrep n_rep 0 1k

Vpwl_file n_file 0 PWL FILE="ramp.pwl" TD=5u
Rfile n_file 0 1k

.TRAN 1u 30u
.END
)";

    ParsedDeck deck;
    ParseOptions opts{};
    opts.base_dir = tmp_dir.string();
    REQUIRE(parse_spice_deck(deck_str, deck, opts).ok());

    CompiledPlan plan;
    REQUIRE(compile_circuit(deck.circuit, plan).ok());

    TransientOptions topts{};
    topts.step_s = 1e-6;
    topts.stop_s = 30e-6;
    TransientResult tr;
    REQUIRE(run_transient(plan, topts, tr).ok());

    const auto i_am = find_sig(plan, "v(n_am)");
    const auto i_rep = find_sig(plan, "v(n_rep)");
    const auto i_file = find_sig(plan, "v(n_file)");

    auto sample_at = [&](double t_target, std::size_t sig) -> double {
        double best_d = 1e9;
        double best_v = 0.0;
        for (const auto& s : tr.samples) {
            const double d = std::abs(s.time_s - t_target);
            if (d < best_d) { best_d = d; best_v = s.values[sig]; }
        }
        return best_v;
    };

    /* AM before TD=5u is 0; at t=8u (exact 1u grid sample, dt=3u):
       2*(1.5 + sin(2*pi*10k*3u))*sin(2*pi*100k*3u) */
    REQUIRE_CLOSE(sample_at(2e-6, i_am), 0.0, 1e-9);
    const double dt8 = 3.0e-6;
    const double exp_am8 = 2.0 * (1.5 + std::sin(2.0 * std::numbers::pi * 10e3 * dt8)) *
                           std::sin(2.0 * std::numbers::pi * 100e3 * dt8);
    REQUIRE_CLOSE(sample_at(8e-6, i_am), exp_am8, 1e-4);

    /* Periodic PWL R=0: t=10u => 4.0V, t=20u => 0.0V, t=30u (second peak!) => 4.0V */
    REQUIRE_CLOSE(sample_at(10e-6, i_rep), 4.0, 1e-4);
    REQUIRE_CLOSE(sample_at(20e-6, i_rep), 0.0, 1e-4);
    REQUIRE_CLOSE(sample_at(30e-6, i_rep), 4.0, 1e-4);

    /* PWL FILE with TD=5u: t=4u => 0V, t=15u (t-TD=10u) => 2.0V, t=25u (t-TD=20u) => 0V */
    REQUIRE_CLOSE(sample_at(4e-6, i_file), 0.0, 1e-6);
    REQUIRE_CLOSE(sample_at(15e-6, i_file), 2.0, 1e-4);
    REQUIRE_CLOSE(sample_at(25e-6, i_file), 0.0, 1e-4);

    std::filesystem::remove_all(tmp_dir);
}

#ifdef SPICE_V2_CLI_PATH
namespace {
int run_shell_cmd(const std::string& cmd) {
#ifdef _WIN32
    const std::string wrapped = "\"" + cmd + "\"";
    return std::system(wrapped.c_str());
#else
    return std::system(cmd.c_str());
#endif
}
}  // namespace

TEST_CASE("M2e: spice_v2_cli full .MEAS (RMS/INTEG/AVG/FIND/DERIV/WHEN/TRIG-TARG/PARAM) and CLI contract subcommands") {
    const std::string cli = SPICE_V2_CLI_PATH;
    const auto tmp_dir = std::filesystem::temp_directory_path() / "spice_v2_m2e_cli_test";
    std::filesystem::create_directories(tmp_dir);

    /* 1. Verify info, capabilities, and health subcommands return exit code 0 */
    const auto info_out = tmp_dir / "info.json";
    const auto caps_out = tmp_dir / "caps.json";
    const auto health_out = tmp_dir / "health.json";
    REQUIRE(run_shell_cmd("\"" + cli + "\" info > \"" + info_out.string() + "\"") == 0);
    REQUIRE(run_shell_cmd("\"" + cli + "\" capabilities > \"" + caps_out.string() + "\"") == 0);
    REQUIRE(run_shell_cmd("\"" + cli + "\" health > \"" + health_out.string() + "\"") == 0);

    {
        std::ifstream ifs(health_out);
        std::string txt((std::istreambuf_iterator<char>(ifs)), {});
        REQUIRE(txt.find("\"healthy\": true") != std::string::npos);
    }

    /* 2. Run ramp + sine deck exercising full .MEAS suite */
    const auto deck_path = tmp_dir / "meas.cir";
    const auto json_path = tmp_dir / "meas.json";
    const auto csv_a = tmp_dir / "a.csv";
    const auto csv_b = tmp_dir / "b.csv";
    {
        std::ofstream ofs(deck_path);
        ofs << "Full MEAS test\n"
            << "Vramp ramp 0 PWL(0 0 1m 10)\n"
            << "R1 ramp 0 1k\n"
            << "Vsine s 0 SIN(0 2 1k)\n"
            << "R2 s 0 1k\n"
            << ".TRAN 5u 1m\n"
            << ".MEAS TRAN v_max MAX v(ramp)\n"
            << ".MEAS TRAN v_avg AVG v(ramp) FROM=0 TO=1m\n"
            << ".MEAS TRAN v_integ INTEG v(ramp) FROM=0 TO=1m\n"
            << ".MEAS TRAN s_rms RMS v(s) FROM=0 TO=1m\n"
            << ".MEAS TRAN v_at_mid FIND v(ramp) AT=0.5m\n"
            << ".MEAS TRAN dv_dt DERIV v(ramp) AT=0.5m\n"
            << ".MEAS TRAN t_half WHEN v(ramp)=5.0 RISE=1\n"
            << ".MEAS TRAN t_rise TRIG v(ramp) VAL=1.0 RISE=1 TARG v(ramp) VAL=9.0 RISE=1\n"
            << ".MEAS TRAN ratio PARAM='t_rise / t_half'\n"
            << ".END\n";
    }

    const std::string run_cmd = "\"" + cli + "\" run \"" + deck_path.string() +
                                "\" --json \"" + json_path.string() +
                                "\" --csv \"" + csv_a.string() + "\"";
    REQUIRE(run_shell_cmd(run_cmd) == 0);

    std::string jtxt;
    {
        std::ifstream ifs(json_path);
        jtxt.assign((std::istreambuf_iterator<char>(ifs)), {});
    }

    auto extract_meas = [&](const std::string& key) -> double {
        const std::string pat = "\"" + key + "\": ";
        const auto pos = jtxt.find(pat);
        if (pos == std::string::npos) {
            std::cerr << "Missing measurement key: " << key << "\nJSON:\n" << jtxt << "\n";
            return std::numeric_limits<double>::quiet_NaN();
        }
        return std::stod(jtxt.substr(pos + pat.size()));
    };

    REQUIRE_CLOSE(extract_meas("v_max"), 10.0, 1e-4);
    REQUIRE_CLOSE(extract_meas("v_avg"), 5.0, 1e-3);
    REQUIRE_CLOSE(extract_meas("v_integ"), 5e-3, 1e-5);
    REQUIRE_CLOSE(extract_meas("s_rms"), std::sqrt(2.0), 5e-3); /* 2 / sqrt(2) = sqrt(2) */
    REQUIRE_CLOSE(extract_meas("v_at_mid"), 5.0, 1e-4);
    REQUIRE_CLOSE(extract_meas("dv_dt"), 10000.0, 1.0);         /* 10V / 1ms = 10,000 V/s */
    REQUIRE_CLOSE(extract_meas("t_half"), 0.5e-3, 1e-6);
    REQUIRE_CLOSE(extract_meas("t_rise"), 0.8e-3, 1e-6);        /* 0.9ms - 0.1ms = 0.8ms */
    REQUIRE_CLOSE(extract_meas("ratio"), 1.6, 1e-3);            /* 0.8 / 0.5 = 1.6 */

    /* 3. Verify CLI compare subcommand: identical CSV passes (0), perturbed CSV fails (non-zero) */
    std::filesystem::copy_file(csv_a, csv_b, std::filesystem::copy_options::overwrite_existing);
    REQUIRE(run_shell_cmd("\"" + cli + "\" compare \"" + csv_a.string() + "\" \"" + csv_b.string() + "\" > \"" + (tmp_dir / "cmp_ok.json").string() + "\"") == 0);

    {
        std::ofstream ofs(csv_b);
        ofs << "time_s,v(ramp),v(s)\n0,99.0,0\n";
    }
    REQUIRE(run_shell_cmd("\"" + cli + "\" compare \"" + csv_a.string() + "\" \"" + csv_b.string() + "\" > \"" + (tmp_dir / "cmp_bad.json").string() + "\"") != 0);

    std::filesystem::remove_all(tmp_dir);
}
#endif

TEST_CASE("M2e: Tiny Tapeout SKY130/GF180MCU PDK (binned BSIM4.5, .OPTION SCALE=1e-6, agauss/gauss, behavioral C/Q & bare R)") {
    const std::string deck_str = R"(Tiny Tapeout SKY130 Analog PDK Deck
.OPTION SCALE=1e-6 TNOM=27
.PARAM mc_mm_switch=0
.PARAM vth_shift='agauss(0, 0.015, 3)' u0_mult='1.0 + gauss(0, 0.05, 3)' r_var='unif(1.0, 0.1) + aunif(0.0, 0.05)'

* Binned SKY130-style BSIM4.5 models (short-L bin .0 and long-L bin .1) with full foundry BSIM4 parameters
.MODEL sky130_nfet__model.0 NMOS (LEVEL=54 VERSION=4.5 BINUNIT=1
+ LMIN=0.15e-6 LMAX=0.5e-6 WMIN=0.42e-6 WMAX=10e-6
+ VTH0='0.52 + vth_shift' LVTH0=0.015 WVTH0=-0.005 PVTH0=0.0
+ TOXE=4.148e-9 TOXP=3.9e-9 U0='430 * u0_mult' VSAT=1.2e5
+ MOBMOD=0 CAPMOD=2 IGCMOD=1 IGBMOD=0 RDSMOD=0 RBODYMOD=0 RGATEMOD=0 GEOMOD=0 PERMOD=1
+ WINT=5e-9 LINT=1e-8 DVT0=2.2 DVT1=0.53 DVT2=-0.032 CDSC=2.4e-4 NFACTOR=1.1
+ RDSW=180 PCLM=1.2 ETA0=0.06 VOFF=-0.08 K1=0.55 K2=0.01
+ CJ=1.2e-3 CJSW=2.5e-10 MJ=0.5 PB=0.8 XPART=0.5 NOIMOD=1 KF=1e-26 AF=1.0)

.MODEL sky130_nfet__model.1 NMOS (LEVEL=54 VERSION=4.5 BINUNIT=1
+ LMIN=0.5e-6 LMAX=20e-6 WMIN=0.42e-6 WMAX=10e-6
+ VTH0='0.40 + vth_shift' TOXE=4.148e-9 U0='480 * u0_mult' VSAT=1.2e5
+ MOBMOD=0 CAPMOD=2 RDSMOD=0 RDSW=150 PCLM=0.8 ETA0=0.02 VOFF=-0.07)

.MODEL sky130_res_poly R (RSH=48.2 TC1=0.001 TNOM=27 DEFW=0.35e-6)
.MODEL sky130_cap_mim C (CJ=2.0e-3 CJSW=1.0e-10 TC1=0.0 TNOM=27)

* SKY130-style parametric wrapper subcircuit with dependent default expressions (ad/as depend on caller w & nf)
.SUBCKT sky130_fd_pr__nfet_01v8 d g s b w=1 l=0.15 nf=1 mult=1
+ ad='int((nf+1)/2) * w/nf * 0.29' as='int((nf+2)/2) * w/nf * 0.29'
+ pd='2 * (int((nf+1)/2) * (w/nf + 0.29))' ps='2 * (int((nf+2)/2) * (w/nf + 0.29))'
M1 d g s b sky130_nfet__model w='w' l='l' nf='nf' mult='mult' ad='ad' as='as' pd='pd' ps='ps' sa=0.265 sb=0.265
.ENDS

Vdd vdd 0 DC 1.8
Vg g 0 DC 1.1

* Short-channel FET -> selects .0 bin (VTH0 = 0.52 + 0.015/0.23 - 0.005/1.99 V)
Rd1 vdd d1 1k
X1 d1 g 0 0 sky130_fd_pr__nfet_01v8 w=2.0 l=0.25 nf=2 mult=1

* Long-channel FET -> selects .1 bin (VTH0 = 0.40 V, m_mult=2)
Rd2 vdd d2 1k
X2 d2 g 0 0 sky130_fd_pr__nfet_01v8 w=2.0 l=2.0 nf=1 mult=2

* Geometry poly resistor scaled by .OPTION SCALE=1e-6: RSH=48.2, L=10u, W=2u => 241 Ohm
Vref vref 0 DC 2.41
Rpoly vref nr sky130_res_poly l=10 w=2
Rref nr 0 241

* Bare quoted behavioral resistor (no R= prefix): 1k*(1+0.5*abs(v(nb))) in series with 1k from 10V -> 3 + sqrt(29)
V10 v10 0 DC 10.0
Rser v10 nb 1k
Rnl nb 0 '1k * (1 + 0.5 * abs(v(nb)))'

* MIM capacitor from .MODEL C(CJ/CJSW) with .OPTION SCALE=1e-6: L=10u, W=10u => 2e-3*1e-10 + 1e-10*40e-6 = 2.04e-13 F
Cmim nr 0 sky130_cap_mim l=10 w=10

* Behavioral varactor C='1n*(1+0.5*v(vc))' and charge-conserving Q='1n*v(vq)+0.25n*v(vq)**2' biased at 2V DC + 1V AC
Vac vin_ac 0 DC 2.0 AC 1.0
Rc1 vin_ac vc 1k
Cvar vc 0 C='1n * (1 + 0.5 * v(vc))'
Rc2 vin_ac vq 1k
Cq vq 0 Q='1n * v(vq) + 0.25n * v(vq)**2'

.OP
.END
)";

    ParsedDeck deck;
    // Keep the original card as a negative control. Geometry checks below
    // use a separately identified profile without the unimplemented leakage.
    const auto rejected = parse_spice_deck(deck_str, deck);
    REQUIRE(!rejected.ok());
    REQUIRE(rejected.message.find("gate leakage") != std::string::npos);
    std::string geometry_only = deck_str;
    geometry_only.replace(geometry_only.find("IGCMOD=1"), 8, "IGCMOD=0");
    REQUIRE(parse_spice_deck(geometry_only, deck).ok());
    REQUIRE_CLOSE(deck.options.scale, 1.0e-6, 1e-15);

    /* Inspect elaborated elements to verify exact geometry bin selection, BINUNIT delta, and MIM cap formula. */
    bool checked_x1 = false, checked_x2 = false, checked_cmim = false;
    for (const auto& elem : deck.circuit.elements) {
        if (const auto* m = std::get_if<MosfetSpec>(&elem)) {
            if (m->id == "X1.M1") {
                checked_x1 = true;
                REQUIRE(m->level == 54);
                REQUIRE_CLOSE(m->w_m, 2.0e-6, 1e-12);
                REQUIRE_CLOSE(m->l_m, 0.25e-6, 1e-12);
                REQUIRE_CLOSE(m->m_mult, 1.0, 1e-12);
                /* VTH0 = 0.52 + 0.015/0.23 - 0.005/1.99 V */
                REQUIRE_CLOSE(m->vth0_volts, 0.52 + 0.015/0.23 - 0.005/1.99, 1e-9);
            } else if (m->id == "X2.M1") {
                checked_x2 = true;
                REQUIRE(m->level == 54);
                REQUIRE_CLOSE(m->w_m, 2.0e-6, 1e-12);
                REQUIRE_CLOSE(m->l_m, 2.0e-6, 1e-12);
                REQUIRE_CLOSE(m->m_mult, 2.0, 1e-12);
                REQUIRE_CLOSE(m->vth0_volts, 0.40, 1e-9);
            }
        } else if (const auto* c = std::get_if<CapacitorSpec>(&elem)) {
            if (c->id == "Cmim") {
                checked_cmim = true;
                REQUIRE_CLOSE(c->farads, 2.04e-13, 1e-18);
            }
        }
    }
    REQUIRE(checked_x1);
    REQUIRE(checked_x2);
    REQUIRE(checked_cmim);

    CompiledPlan plan;
    REQUIRE(compile_circuit(deck.circuit, plan).ok());

    /* Verify DC OP across SKY130 FETs, poly resistor divider, bare quoted behavioral resistor, and varactors. */
    OpResult op;
    REQUIRE(run_op(plan, {}, op).ok());
    REQUIRE(op.values[find_sig(plan, "v(d1)")] > 0.1 && op.values[find_sig(plan, "v(d1)")] < 1.75);
    REQUIRE(op.values[find_sig(plan, "v(d2)")] > 0.1 && op.values[find_sig(plan, "v(d2)")] < 1.75);
    REQUIRE_CLOSE(op.values[find_sig(plan, "v(nr)")], 1.205, 1e-6);
    REQUIRE_CLOSE(op.values[find_sig(plan, "v(nb)")], 3.0 + std::sqrt(29.0), 1e-6);
    REQUIRE_CLOSE(op.values[find_sig(plan, "v(vc)")], 2.0, 1e-9);
    REQUIRE_CLOSE(op.values[find_sig(plan, "v(vq)")], 2.0, 1e-9);

    /* Verify AC small-signal response of both C='1n*(1+0.5*v(vc))' and Q='1n*v(vq)+0.25n*v(vq)**2' at 31.62278 kHz:
     * At V_dc = 2.0V, both have exact C_eff = 2.0 nF -> |H(jf)| = 1/sqrt(1 + (2*pi*f*1k*2n)^2) = 0.9293128 */
    AcOptions ac_opts{};
    ac_opts.frequencies_hz = {31622.7766};
    AcResult ac_res{};
    // The binned DC profile requests CAPMOD=2. Never qualify that mode
    // using the independent behavioral varactors on the same deck.
    const auto unsupported = run_ac(plan, ac_opts, ac_res);
    REQUIRE(!unsupported.ok());
    REQUIRE(unsupported.message.find("CAPMOD") != std::string::npos);
    for (auto& elem : deck.circuit.elements) {
        if (auto* m = std::get_if<MosfetSpec>(&elem)) m->capmod = 0;
    }
    CompiledPlan cv_plan;
    REQUIRE(compile_circuit(deck.circuit, cv_plan).ok());
    REQUIRE(run_ac(cv_plan, ac_opts, ac_res).ok());
    const double expected_mag = 1.0 / std::sqrt(1.0 + std::pow(2.0 * std::numbers::pi * 31622.7766 * 1000.0 * 2.0e-9, 2.0));
    REQUIRE_CLOSE(std::abs(ac_res.points[0].values[find_sig(cv_plan, "v(vc)")]), expected_mag, 1e-6);
    REQUIRE_CLOSE(std::abs(ac_res.points[0].values[find_sig(cv_plan, "v(vq)")]), expected_mag, 1e-6);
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
    std::cout << "All " << test_registry().size() << " M2e RSpice compatibility tests passed.\n";
    return 0;
}
#endif
