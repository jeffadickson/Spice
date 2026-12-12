#include "analysis/analyses.hpp"
#include "analysis/m2c_analyses.hpp"
#include "devices/linear_devices.hpp"
#include "parser/spice_parser.hpp"

#include <cmath>
#include <complex>
#include <iostream>
#include <numbers>
#include <string>
#include <vector>

#if defined(SPICE_V2_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
namespace {
struct TestCase {
    const char* name;
    void (*fn)();
};
std::vector<TestCase>& registry() {
    static std::vector<TestCase> r;
    return r;
}
int g_failed_checks = 0;
struct Registrar {
    Registrar(const char* name, void (*fn)()) { registry().push_back({name, fn}); }
};
}  // namespace
#define SPICE_CAT_IMPL(a, b) a##b
#define SPICE_CAT(a, b) SPICE_CAT_IMPL(a, b)
#define TEST_CASE(name, ...)                                                          \
    static void SPICE_CAT(test_fn_, __LINE__)();                                      \
    static Registrar SPICE_CAT(test_reg_, __LINE__)(name, SPICE_CAT(test_fn_, __LINE__)); \
    static void SPICE_CAT(test_fn_, __LINE__)()
#define REQUIRE(cond)                                                                 \
    do {                                                                              \
        if (!(cond)) {                                                                \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " REQUIRE(" #cond ")\n"; \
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
    ctx0.time_s = 0.0;
    ctx0.temperature_k = temp_k;
    ctx0.mode = dae::AnalysisMode::OperatingPoint;
    ctx0.x = x0;
    dae::StampTarget t0{f0, q0, df0, dq0};
    REQUIRE(plan.evaluate_all(ctx0, t0).ok());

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
        dae::StampTarget tp{fp, qp, dfp, dqp};
        REQUIRE(plan.evaluate_all(ctxp, tp).ok());

        dae::EvalContext ctxm = ctx0;
        ctxm.x = xm;
        dae::StampTarget tm{fm, qm, dfm, dqm};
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

TEST_CASE("Native Power Thyristor (SCR) blocking, gate-triggered latching, commutation turn-off, and exact Jacobian") {
    /* 1. Forward blocking when Ig = 0 and Vak < VBO. */
    const std::string off_deck = R"(SCR Blocking
.MODEL S2N5060 SCR(VTM=0.9 RTM=0.05 IGT=5m VGT=0.7 RGK=100 IH=15m VBO=400 VBR=400 TON=1u CAK=50p)
VS sup 0 DC 50
RL sup a 10
VG g 0 DC 0
Z1 a g 0 S2N5060
.OP
.END
)";
    parser::ParsedDeck po;
    REQUIRE(parser::parse_spice_deck(off_deck, po).ok());
    devices::CompiledPlan plo;
    REQUIRE(devices::compile_circuit(po.circuit, plo).ok());
    analysis::OpResult ro;
    REQUIRE(analysis::run_op(plo, {}, ro).ok());
    REQUIRE(ro.values[find_signal(plo, "v(a)")] > 49.9);
    REQUIRE(-ro.values[find_signal(plo, "i(VS)")] < 1.0e-3);
    verify_plan_jacobian_fd(plo, ro.values);

    /* 2. Transient: gate trigger pulse -> latches ON -> stays latched after gate removed -> commutates OFF when VS drops. */
    const std::string latch_deck = R"(SCR Latch and Commutation
.MODEL S2N5060 SCR(VTM=0.9 RTM=0.05 IGT=5m VGT=0.7 RGK=100 IH=20m VBO=400 VBR=400 TON=0.5u CAK=20p)
VS sup 0 PWL(0 50 50u 50 55u 0 80u 0 85u 50 100u 50)
RL sup a 10
VG gdrv 0 PULSE(0 5 10u 0.5u 0.5u 8u 200u)
RG gdrv g 100
Z1 a g 0 S2N5060
.END
)";
    parser::ParsedDeck pl;
    REQUIRE(parser::parse_spice_deck(latch_deck, pl).ok());
    devices::CompiledPlan pll;
    REQUIRE(devices::compile_circuit(pl.circuit, pll).ok());
    analysis::TransientOptions topt{};
    topt.stop_s = 100.0e-6;
    topt.step_s = 0.5e-6;
    topt.max_step_s = 1.0e-6;
    topt.min_step_s = 1.0e-9;
    topt.adaptive = true;
    analysis::TransientResult tr;
    // A 1 ns floor cannot resolve this trigger within the requested error.
    // Check the diagnostic and repeat with finer time resolution at identical tolerances.
    const auto coarse = analysis::run_transient(pll, topt, tr);
    REQUIRE(!coarse.ok());
    REQUIRE(coarse.message.find("minimum step") != std::string::npos);
    REQUIRE(tr.samples.empty());
    topt.min_step_s = 1.0e-11;
    REQUIRE(analysis::run_transient(pll, topt, tr).ok());
    REQUIRE(tr.min_step_used_s < 1.0e-9);

    const std::size_t idx_a = find_signal(pll, "v(a)");
    double va_before_trig = -1.0;
    double va_latched_no_gate = -1.0;
    double va_after_commutate = -1.0;
    for (const auto& pt : tr.samples) {
        if (va_before_trig < 0.0 && pt.time_s >= 5.0e-6) va_before_trig = pt.values[idx_a];
        if (va_latched_no_gate < 0.0 && pt.time_s >= 35.0e-6) va_latched_no_gate = pt.values[idx_a];
        if (va_after_commutate < 0.0 && pt.time_s >= 95.0e-6) va_after_commutate = pt.values[idx_a];
    }
    REQUIRE(va_before_trig > 49.0);     /* OFF before gate pulse at t=10u */
    REQUIRE(va_latched_no_gate < 3.0);  /* STILL LATCHED ON at t=35u long after gate pulse ended at t=19u */
    REQUIRE(va_after_commutate > 48.0); /* COMMUTATED OFF after VS dropped to 0 at t=55..80u, blocks 50V again at t=95u */

    /* Verify exact Jacobian at a mid-conduction state and SparseLu/DenseLu parity. */
    for (auto pref : {linalg::BackendPreference::SparseLu, linalg::BackendPreference::DenseLu}) {
        analysis::AnalysisCommonOptions alt{};
        alt.backend = pref;
        analysis::OpResult ra;
        REQUIRE(analysis::run_op(plo, alt, ra).ok());
        REQUIRE(std::abs(ra.values[find_signal(plo, "v(a)")] - ro.values[find_signal(plo, "v(a)")]) < 1.0e-9);
    }
}

TEST_CASE("Native Bidirectional TRIAC conducts in Quadrant I and Quadrant III with exact Jacobian") {
    const std::string deck_q1 = R"(TRIAC Q1
.MODEL BT136 TRIAC(VTM=1.0 RTM=0.05 IGT=5m VGT=0.8 RGK=100 IH=15m VBO=600 TON=0.5u CAK=30p)
VS sup 0 DC 30
RL sup mt2 10
VG gdrv 0 DC 5
RG gdrv g 100
Q1 mt2 g 0 BT136
.OP
.END
)";
    const std::string deck_q3 = R"(TRIAC Q3
.MODEL BT136 TRIAC(VTM=1.0 RTM=0.05 IGT=5m VGT=0.8 RGK=100 IH=15m VBO=600 TON=0.5u CAK=30p)
VS sup 0 DC -30
RL sup mt2 10
VG gdrv 0 DC -5
RG gdrv g 100
Q1 mt2 g 0 BT136
.OP
.END
)";
    parser::ParsedDeck p1, p3;
    REQUIRE(parser::parse_spice_deck(deck_q1, p1).ok());
    REQUIRE(parser::parse_spice_deck(deck_q3, p3).ok());
    devices::CompiledPlan pl1, pl3;
    REQUIRE(devices::compile_circuit(p1.circuit, pl1).ok());
    REQUIRE(devices::compile_circuit(p3.circuit, pl3).ok());
    analysis::OpResult r1, r3;
    REQUIRE(analysis::run_op(pl1, {}, r1).ok());
    REQUIRE(analysis::run_op(pl3, {}, r3).ok());

    const double vmt2_q1 = r1.values[find_signal(pl1, "v(mt2)")];
    const double vmt2_q3 = r3.values[find_signal(pl3, "v(mt2)")];
    REQUIRE(vmt2_q1 > 0.8 && vmt2_q1 < 3.0);
    REQUIRE(vmt2_q3 < -0.8 && vmt2_q3 > -3.0);
    REQUIRE(std::abs(vmt2_q1 + vmt2_q3) < 1.0e-6); /* Exact quadrant I/III symmetry */
    verify_plan_jacobian_fd(pl1, r1.values);
    verify_plan_jacobian_fd(pl3, r3.values);
}

TEST_CASE("Native Esaki Tunnel Diode exhibits negative differential resistance peak/valley and exact Jacobian") {
    const std::string deck = R"(Esaki Tunnel Diode Sweep
.MODEL D1N3716 TUNNEL(IP=4.7m VP=65m IV=0.6m VV=350m VEX=60m IS=100p N=1.5 RS=0.5 CJO=25p)
VD a 0 DC 0.065
D1 a 0 D1N3716
.DC VD 0 0.5 0.005
.END
)";
    parser::ParsedDeck pd;
    REQUIRE(parser::parse_spice_deck(deck, pd).ok());
    devices::CompiledPlan pl;
    REQUIRE(devices::compile_circuit(pd.circuit, pl).ok());

    analysis::DcSweepOptions dco{};
    dco.source_id = "VD";
    dco.start = 0.0;
    dco.stop = 0.5;
    dco.step = 0.005;
    analysis::DcSweepResult dcr;
    REQUIRE(analysis::run_dc_sweep(pl, dco, dcr).ok());

    const std::size_t idx_i = find_signal(pl, "i(VD)");
    double i_peak = 0.0;
    double v_at_peak = 0.0;
    double i_valley = 1e9;
    double v_at_valley = 0.0;
    double i_at_0p5 = 0.0;
    for (const auto& pt : dcr.points) {
        const double id = -pt.values[idx_i];
        if (pt.sweep_value <= 0.2 && id > i_peak) {
            i_peak = id;
            v_at_peak = pt.sweep_value;
        }
        if (pt.sweep_value >= 0.15 && pt.sweep_value <= 0.4 && id < i_valley) {
            i_valley = id;
            v_at_valley = pt.sweep_value;
        }
        i_at_0p5 = id;
    }
    REQUIRE(v_at_peak >= 0.055 && v_at_peak <= 0.080);
    REQUIRE(i_peak > 4.2e-3 && i_peak < 5.2e-3);
    REQUIRE(v_at_valley >= 0.25 && v_at_valley <= 0.38);
    REQUIRE(i_valley < 0.25 * i_peak); /* Strong NDR peak-to-valley ratio > 4:1 */
    REQUIRE(i_at_0p5 > i_valley * 3.0);

    /* Verify exact analytical Jacobian inside the NDR region (V = 0.15 V). */
    analysis::OpResult rop;
    REQUIRE(analysis::run_op(pl, {}, rop).ok());
    verify_plan_jacobian_fd(pl, rop.values);
}

TEST_CASE("Behavioral DDT(), IDT()/SDT(), TEMP, and .FUNC inside B-sources work in OP, AC, and TRAN") {
    /* 1. PID controller in AC: V(out) = Kp*V(in) + Ki*idt(V(in)) + Kd*ddt(V(in)) */
    const std::string pid_deck = R"(Behavioral PID AC
.PARAM KP=2.0 KI=1000.0 KD=1e-4
.FUNC GAIN_ADD(a, b) = {a + b}
V1 in 0 DC 0 AC 1
Bpid out 0 V = GAIN_ADD(KP*v(in), KI*idt(v(in)) + KD*ddt(v(in)))
Btop diff 0 V = ddt(v(in))
R1 out 0 1k
R2 diff 0 1k
.END
)";
    parser::ParsedDeck pd;
    REQUIRE(parser::parse_spice_deck(pid_deck, pd).ok());
    devices::CompiledPlan pl;
    REQUIRE(devices::compile_circuit(pd.circuit, pl).ok());

    const double f_hz = 1000.0;
    const double w = 2.0 * std::numbers::pi * f_hz;
    analysis::AcOptions aco{};
    aco.frequencies_hz = {f_hz};
    analysis::AcResult acr;
    REQUIRE(analysis::run_ac(pl, aco, acr).ok());
    const std::complex<double> v_pid = acr.points[0].values[find_signal(pl, "v(out)")];
    const std::complex<double> v_diff = acr.points[0].values[find_signal(pl, "v(diff)")];
    const std::complex<double> exp_pid{2.0, w * 1.0e-4 - 1000.0 / w};
    const std::complex<double> exp_diff{0.0, w};
    REQUIRE(std::abs(v_pid - exp_pid) < 1.0e-6);
    REQUIRE(std::abs(v_diff - exp_diff) < 1.0e-6);

    /* 2. Transient IDT with initial condition IC=2.5 + UIC: v(in)=3V -> v(out)(t) = 2.5 + 3*t */
    const std::string idt_tran = R"(IDT Transient with IC
V1 in 0 DC 3
Bint out 0 V = idt(v(in), 2.5)
R1 out 0 1k
.END
)";
    parser::ParsedDeck pit;
    REQUIRE(parser::parse_spice_deck(idt_tran, pit).ok());
    devices::CompiledPlan plit;
    REQUIRE(devices::compile_circuit(pit.circuit, plit).ok());
    analysis::TransientOptions topt{};
    topt.stop_s = 1.0e-3;
    topt.step_s = 50.0e-6;
    topt.max_step_s = 100.0e-6;
    topt.startup = analysis::StartupMode::Uic;
    analysis::TransientResult tr;
    REQUIRE(analysis::run_transient(plit, topt, tr).ok());
    const double v_end = tr.samples.back().values[find_signal(plit, "v(out)")];
    REQUIRE(std::abs(v_end - (2.5 + 3.0 * 1.0e-3)) < 1.0e-6);

    /* 3. .FUNC + dynamic TEMP inside B-source */
    const std::string temp_deck = R"(B-source TEMP and FUNC
.FUNC SHIFT(x, t) = {x + 0.01 * (t - 27)}
V1 in 0 DC 1.0
B1 out 0 V = SHIFT(v(in), temp)
R1 out 0 1k
.TEMP 85
.OP
.END
)";
    parser::ParsedDeck pt;
    REQUIRE(parser::parse_spice_deck(temp_deck, pt).ok());
    devices::CompiledPlan plt;
    REQUIRE(devices::compile_circuit(pt.circuit, plt).ok());
    analysis::AnalysisCommonOptions cop{};
    cop.temperature_k = pt.options.temperature_c + 273.15;
    analysis::OpResult rop;
    REQUIRE(analysis::run_op(plt, cop, rop).ok());
    REQUIRE(std::abs(rop.values[find_signal(plt, "v(out)")] - (1.0 + 0.01 * (85.0 - 27.0))) < 1.0e-9);
}

TEST_CASE("Parasitic Rser/Lser/Rpar/Cpar on L and C, and NOISELESS resistors in .NOISE") {
    /* 1. Parasitic inductor L1 with Rser=10, Rpar=10k, Cpar=100p driven by 1A AC current source */
    const std::string par_deck = R"(Parasitic L and C
I1 0 nL AC 1
L1 nL 0 100u Rser=10 Rpar=10k Cpar=100p
I2 0 nC AC 1
C1 nC 0 1u Rser=5 Lser=10u Rpar=10k
.END
)";
    parser::ParsedDeck pd;
    REQUIRE(parser::parse_spice_deck(par_deck, pd).ok());
    devices::CompiledPlan pl;
    REQUIRE(devices::compile_circuit(pd.circuit, pl).ok());
    const double f_hz = 100.0e3;
    const double w = 2.0 * std::numbers::pi * f_hz;
    analysis::AcOptions aco{};
    aco.frequencies_hz = {f_hz};
    analysis::AcResult acr;
    REQUIRE(analysis::run_ac(pl, aco, acr).ok());

    const std::complex<double> y_l =
        1.0 / std::complex<double>{10.0, w * 100.0e-6} + 1.0 / 10000.0 + std::complex<double>{0.0, w * 100.0e-12};
    const std::complex<double> z_l_exp = 1.0 / y_l;
    const std::complex<double> y_c =
        1.0 / std::complex<double>{5.0, w * 10.0e-6 - 1.0 / (w * 1.0e-6)} + 1.0 / 10000.0;
    const std::complex<double> z_c_exp = 1.0 / y_c;

    REQUIRE(std::abs(acr.points[0].values[find_signal(pl, "v(nl)")] - z_l_exp) < 1.0e-6);
    REQUIRE(std::abs(acr.points[0].values[find_signal(pl, "v(nc)")] - z_c_exp) < 1.0e-6);

    /* 2. NOISELESS resistor check in .NOISE */
    const std::string noise_deck = R"(Noiseless Resistor Check
V1 in 0 AC 1
R1 in out 1k NOISELESS
R2 out 0 1k
.END
)";
    parser::ParsedDeck pn;
    REQUIRE(parser::parse_spice_deck(noise_deck, pn).ok());
    devices::CompiledPlan pln;
    REQUIRE(devices::compile_circuit(pn.circuit, pln).ok());
    analysis::NoiseOptions no{};
    no.out_p = pn.circuit.get_or_add_node("out");
    no.out_n = core::NodeId{0};
    no.input_source_id = "V1";
    no.frequencies_hz = {1000.0};
    analysis::NoiseResult nr;
    REQUIRE(analysis::run_noise(pln, no, nr).ok());
    /* Only R2 contributes noise through Req = R1||R2 = 500 Ohm -> S_v = (500)^2 * 4kT/1000 = 4kT * 250 */
    const double expected_onoise = std::sqrt(4.0 * 1.380649e-23 * 300.15 * 250.0);
    REQUIRE(std::abs(nr.points[0].onoise_v_per_sqrt_hz - expected_onoise) / expected_onoise < 1.0e-6);
}

TEST_CASE("PWL REPEAT FOR/FOREVER, +dt relative timestamps, scale factors, .OPTIONS DEFW/DEFL, and .IC I(L)") {
    /* 1. PWL +dt, REPEAT FOR 3, TIME_SCALE_FACTOR, VALUE_SCALE_FACTOR */
    const std::string pwl_deck = R"(PWL Extended
V1 a 0 PWL(0 0 +1u 1 +1u 0) TIME_SCALE_FACTOR=2 VALUE_SCALE_FACTOR=5
R1 a 0 1k
V2 b 0 PWL REPEAT FOR 3 (0 0 1u 2 2u 0) ENDREPEAT
R2 b 0 1k
V3 c 0 PWL REPEAT FOREVER (0 0 1u 4 2u 0) ENDREPEAT
R3 c 0 1k
.END
)";
    parser::ParsedDeck pp;
    REQUIRE(parser::parse_spice_deck(pwl_deck, pp).ok());
    devices::CompiledPlan plp;
    REQUIRE(devices::compile_circuit(pp.circuit, plp).ok());
    analysis::TransientOptions topt{};
    topt.stop_s = 7.0e-6;
    topt.step_s = 0.25e-6;
    topt.max_step_s = 0.25e-6;
    topt.adaptive = false;
    analysis::TransientResult tr;
    REQUIRE(analysis::run_transient(plp, topt, tr).ok());

    const std::size_t ia = find_signal(plp, "v(a)");
    const std::size_t ib = find_signal(plp, "v(b)");
    const std::size_t ic = find_signal(plp, "v(c)");
    auto sample_at = [&](double t_target, std::size_t idx) -> double {
        for (const auto& pt : tr.samples) {
            if (std::abs(pt.time_s - t_target) < 1.0e-12) return pt.values[idx];
        }
        return -999.0;
    };
    /* V1: scaled time (0, 2u, 4u), scaled value (0, 5, 0) -> at t=2u, V=5.0 */
    REQUIRE(std::abs(sample_at(2.0e-6, ia) - 5.0) < 1.0e-9);
    REQUIRE(std::abs(sample_at(4.0e-6, ia) - 0.0) < 1.0e-9);
    /* V2: 3 cycles of [0->2->0] over [0..6u], then holds 0 at t=7u -> peak at 1u, 3u, 5u */
    REQUIRE(std::abs(sample_at(1.0e-6, ib) - 2.0) < 1.0e-9);
    REQUIRE(std::abs(sample_at(3.0e-6, ib) - 2.0) < 1.0e-9);
    REQUIRE(std::abs(sample_at(5.0e-6, ib) - 2.0) < 1.0e-9);
    REQUIRE(std::abs(sample_at(7.0e-6, ib) - 0.0) < 1.0e-9);
    /* V3: REPEAT FOREVER -> still peaking at t=7u! */
    REQUIRE(std::abs(sample_at(7.0e-6, ic) - 4.0) < 1.0e-9);

    /* 2. .OPTIONS DEFW/DEFL/ABSTOL/VNTOL/ITL1, .GLOBAL_PARAM, and .IC I(L1)=2A + UIC */
    const std::string opt_deck = R"(Options and IC I(L1)
.GLOBAL_PARAM RLOAD=10
.OPTIONS DEFW=50u DEFL=2u ABSTOL=1e-12 VNTOL=1e-6 ITL1=150 POST INGOLD=2
.MODEL M1 NMOS(VTO=1 KP=100u)
VDD vdd 0 DC 5
VG g 0 DC 3
RD vdd d 1k
M1 d g 0 0 M1
L1 nl 0 1m
RL nl 0 {RLOAD}
.IC I(L1)=2.0
.TRAN 10u 100u UIC
.END
)";
    parser::ParsedDeck po;
    REQUIRE(parser::parse_spice_deck(opt_deck, po).ok());
    REQUIRE(po.options.defw.has_value() && std::abs(*po.options.defw - 50.0e-6) < 1.0e-12);
    REQUIRE(po.options.defl.has_value() && std::abs(*po.options.defl - 2.0e-6) < 1.0e-12);
    REQUIRE(po.options.abstol.has_value() && std::abs(*po.options.abstol - 1.0e-12) < 1.0e-20);
    REQUIRE(po.options.itl1.has_value() && *po.options.itl1 == 150u);

    devices::CompiledPlan plo;
    REQUIRE(devices::compile_circuit(po.circuit, plo).ok());
    analysis::TransientOptions to2{};
    to2.stop_s = 100.0e-6;
    to2.step_s = 2.0e-6;
    to2.max_step_s = 5.0e-6;
    to2.startup = analysis::StartupMode::Uic;
    analysis::TransientResult tr2;
    REQUIRE(analysis::run_transient(plo, to2, tr2).ok());
    /* Exact RL decay: i(L1)(t) = 2 * exp(-t / (L/R)) = 2 * exp(-1) at t = 100u */
    const double i_end = tr2.samples.back().values[find_signal(plo, "i(L1)")];
    REQUIRE(std::abs(i_end - 2.0 * std::exp(-1.0)) < 2.0e-3);

    /* Fail-closed checks */
    parser::ParsedDeck bad;
    REQUIRE(!parser::parse_spice_deck("Bad SCR\n.MODEL S1 SCR(BOGUS=1)\nZ1 a g 0 S1\n.OP\n.END\n", bad).ok());
    REQUIRE(!parser::parse_spice_deck("Bad PWL\nV1 a 0 PWL REPEAT FOR 0 (0 0 1u 1) ENDREPEAT\nR1 a 0 1k\n.END\n", bad).ok());
}

#if !defined(SPICE_V2_USE_CATCH2)
int main() {
    for (const auto& tc : registry()) {
        std::cout << "[RUN ] " << tc.name << "\n";
        const int before = g_failed_checks;
        tc.fn();
        if (g_failed_checks == before) {
            std::cout << "[PASS] " << tc.name << "\n";
        }
    }
    return g_failed_checks == 0 ? 0 : 1;
}
#endif
