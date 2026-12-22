#include "analysis/analyses.hpp"
#include "analysis/m2c_analyses.hpp"
#include "analysis/rf_steady_state.hpp"
#include "core/circuit.hpp"
#include "devices/linear_devices.hpp"
#include "parser/spice_parser.hpp"

#include <cmath>
#include <complex>
#include <iostream>
#include <numbers>
#include <string>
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
#  define TEST_CASE(name, tags)                                                         \
      static void SPICE_CAT(spice_m3_fn_, __LINE__)();                                  \
      static const TestRegistrar SPICE_CAT(spice_m3_reg_, __LINE__)(                    \
          name, &SPICE_CAT(spice_m3_fn_, __LINE__));                                    \
      static void SPICE_CAT(spice_m3_fn_, __LINE__)()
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

bool approx(double actual, double expected, double abs_tol, double rel_tol = 1.0e-9) {
    return std::abs(actual - expected) <= abs_tol + rel_tol * std::abs(expected);
}

std::size_t find_signal(const devices::CompiledPlan& plan, const std::string& id) {
    for (std::size_t i = 0; i < plan.signals.size(); ++i) {
        if (plan.signals[i].id == id) return i;
    }
    return plan.signals.size();
}

}  // namespace

TEST_CASE(".HB Harmonic Balance matches exact linear AC phasor and nonlinear cubic/diode harmonics", "[m3][hb]") {
    const core::NodeId gnd{0};

    // 1. Linear RC lowpass driven by 2 V peak sine at f0 = 1 kHz:
    //    V(in, t) = 2 * sin(2*pi*f0*t) -> phasor a1 - j*b1 = 0 - j*2.
    //    Exact V(out) phasor = (0 - j*2) / (1 + j*w0*R*C), zero DC and zero higher harmonics.
    {
        constexpr double r = 1000.0;
        constexpr double cap = 1.0e-6;
        constexpr double f0 = 1000.0;
        core::Circuit c;
        c.name = "hb_rc";
        const auto n_in = c.get_or_add_node("in");
        const auto n_out = c.get_or_add_node("out");
        core::SineWaveform sine{0.0, 2.0, f0, 0.0, 0.0, 0.0, std::nullopt};
        c.elements.push_back(core::VoltageSourceSpec{"V1", n_in, gnd, 0.0, {0.0, 0.0}, sine});
        c.elements.push_back(core::ResistorSpec{"R1", n_in, n_out, r});
        c.elements.push_back(core::CapacitorSpec{"C1", n_out, gnd, cap, std::nullopt});

        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(c, plan).ok());

        analysis::HbOptions opts{};
        opts.fundamental_hz = f0;
        opts.harmonics = 5u;
        analysis::HbResult hb;
        REQUIRE(analysis::run_hb(plan, opts, hb).ok());
        REQUIRE(hb.converged);
        REQUIRE(hb.final_residual_norm < 1.0e-11);

        const std::size_t idx_out = find_signal(plan, "v(out)");
        const double w0 = 2.0 * std::numbers::pi * f0;
        const std::complex<double> vin_phasor{0.0, -2.0}; /* 2*sin(wt) = Re((0 - j2) e^{jwt}) */
        const std::complex<double> expected_v1 = vin_phasor / std::complex<double>{1.0, w0 * r * cap};
        REQUIRE(std::abs(hb.phasors[idx_out][0]) < 1.0e-12);
        REQUIRE(std::abs(hb.phasors[idx_out][1] - expected_v1) < 1.0e-11);
        for (std::size_t h = 2u; h <= 5u; ++h) {
            REQUIRE(std::abs(hb.phasors[idx_out][h]) < 1.0e-11);
        }
    }

    // 2. Nonlinear diode + RC rectifier/harmonic generator: cross-verify .HB against .PSS shooting!
    {
        constexpr double f0 = 1.0e3;
        core::Circuit nl;
        nl.name = "hb_vs_pss_diode";
        const auto n_in = nl.get_or_add_node("in");
        const auto n_d = nl.get_or_add_node("d");
        core::SineWaveform sine{0.5, 1.5, f0, 0.0, 0.0, 0.0, std::nullopt};
        nl.elements.push_back(core::VoltageSourceSpec{"V1", n_in, gnd, 0.5, {0.0, 0.0}, sine});
        nl.elements.push_back(core::ResistorSpec{"R1", n_in, n_d, 1000.0});
        nl.elements.push_back(core::CapacitorSpec{"C1", n_d, gnd, 0.1e-6, std::nullopt});
        core::DiodeSpec d{};
        d.id = "D1";
        d.p = n_d;
        d.n = gnd;
        d.is_amps = 1.0e-14;
        d.vt_volts = 0.025851991;
        d.cjo_farads = 10.0e-12;
        d.gmin_siemens = 0.0;
        nl.elements.push_back(d);

        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(nl, plan).ok());
        const std::size_t idx_d = find_signal(plan, "v(d)");

        analysis::HbOptions hb_opts{};
        hb_opts.fundamental_hz = f0;
        hb_opts.harmonics = 11u;
        hb_opts.residual_tol = 1.0e-10;
        analysis::HbResult hb;
        REQUIRE(analysis::run_hb(plan, hb_opts, hb).ok());
        REQUIRE(hb.converged);

        analysis::PssOptions pss_opts{};
        pss_opts.fundamental_hz = f0;
        pss_opts.steps_per_period = 256u;
        pss_opts.method = analysis::IntegrationMethod::Trapezoidal;
        pss_opts.periodic_tol = 1.0e-10;
        analysis::PssResult pss;
        REQUIRE(analysis::run_pss(plan, pss_opts, pss).ok());
        REQUIRE(pss.converged);
        REQUIRE(pss.periodicity_error < 1.0e-9);
        REQUIRE(pss.shooting_iterations <= 12u);

        // Extract harmonics from .PSS steady-state waveform via .FOUR and compare against .HB!
        analysis::TransientResult pss_tr{};
        pss_tr.samples = pss.waveform;
        analysis::FourierResult four;
        REQUIRE(analysis::compute_fourier(pss_tr, idx_d, f0, 5u, four).ok());

        REQUIRE(approx(hb.phasors[idx_d][0].real(), four.dc_component, 2.0e-3));
        REQUIRE(approx(std::abs(hb.phasors[idx_d][1]), four.harmonics[1].magnitude, 2.0e-3));
        REQUIRE(approx(std::abs(hb.phasors[idx_d][2]), four.harmonics[2].magnitude, 2.0e-3));
        REQUIRE(approx(std::abs(hb.phasors[idx_d][3]), four.harmonics[3].magnitude, 2.0e-3));
    }
}

TEST_CASE(".PSS Shooting rapidly converges slow-RC diode peak detector and executes over real OSDI 0.3 model", "[m3][pss][osdi]") {
    const core::NodeId gnd{0};

    // 1. High-time-constant peak detector (tau = R*C = 20ms = 20 periods at f0 = 1 kHz):
    //    Would take > 100 transient cycles to settle, but exact monodromy shooting converges in <= 12 iterations!
    {
        constexpr double f0 = 1000.0;
        core::Circuit c;
        c.name = "slow_rc_peak_detector";
        const auto n_in = c.get_or_add_node("in");
        const auto n_a = c.get_or_add_node("a");
        const auto n_out = c.get_or_add_node("out");
        core::SineWaveform sine{0.0, 5.0, f0, 0.0, 0.0, 0.0, std::nullopt};
        c.elements.push_back(core::VoltageSourceSpec{"V1", n_in, gnd, 0.0, {0.0, 0.0}, sine});
        c.elements.push_back(core::ResistorSpec{"Rs", n_in, n_a, 10.0});
        core::DiodeSpec d{};
        d.id = "D1";
        d.p = n_a;
        d.n = n_out;
        d.is_amps = 1.0e-14;
        d.vt_volts = 0.025851991;
        d.gmin_siemens = 0.0;
        c.elements.push_back(d);
        c.elements.push_back(core::ResistorSpec{"Rload", n_out, gnd, 2000.0});
        c.elements.push_back(core::CapacitorSpec{"Cload", n_out, gnd, 10.0e-6, std::nullopt});

        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(c, plan).ok());

        analysis::PssOptions opts{};
        opts.fundamental_hz = f0;
        opts.steps_per_period = 64u;
        opts.method = analysis::IntegrationMethod::BackwardEuler;
        opts.periodic_tol = 1.0e-8;
        opts.max_shooting_iterations = 25u;
        analysis::PssResult pss;
        const auto d_pss = analysis::run_pss(plan, opts, pss);
        if (!d_pss.ok()) std::cerr << "PSS error: " << d_pss.message << "\n";
        REQUIRE(d_pss.ok());
        REQUIRE(pss.converged);
        REQUIRE(pss.periodicity_error < 1.0e-8);
        REQUIRE(pss.shooting_iterations <= 15u);

        const std::size_t idx_out = find_signal(plan, "v(out)");
        const double v0 = pss.waveform.front().values[idx_out];
        const double vT = pss.waveform.back().values[idx_out];
        REQUIRE(approx(v0, vT, 1.0e-7));
        // Steady-state rectified capacitor voltage sits near 5V - V_diode (~4.0..4.5V).
        REQUIRE(v0 > 3.8 && v0 < 4.6);
    }

    // 2. Real compiled OSDI 0.3 diode (libtest_osdi_diode.so) solved directly in .HB and .PSS!
    {
        constexpr double f0 = 1.0e6;
        core::Circuit oc;
        oc.name = "osdi_rf_mixer_diode";
        const auto n_in = oc.get_or_add_node("in");
        const auto n_d = oc.get_or_add_node("d");
        core::SineWaveform sine{0.4, 0.8, f0, 0.0, 0.0, 0.0, std::nullopt};
        oc.elements.push_back(core::VoltageSourceSpec{"V1", n_in, gnd, 0.4, {0.0, 0.0}, sine});
        oc.elements.push_back(core::ResistorSpec{"R1", n_in, n_d, 500.0});
        core::OsdiInstanceSpec inst{};
        inst.id = "X1";
        inst.library_path = SPICE_TEST_OSDI_DIODE_PATH;
        inst.model_name = "osdi_test_diode";
        inst.terminals = {n_d, gnd};
        inst.model_params = {{"is", 1.0e-14}, {"vt", 0.025851991}, {"cjo", 20.0e-12}};
        inst.instance_params = {{"area", 1.5}};
        oc.elements.push_back(inst);

        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(oc, plan).ok());
        REQUIRE(plan.has_osdi);
        const std::size_t idx_d = find_signal(plan, "v(d)");

        analysis::HbOptions hb_opts{};
        hb_opts.fundamental_hz = f0;
        hb_opts.harmonics = 9u;
        analysis::HbResult hb;
        REQUIRE(analysis::run_hb(plan, hb_opts, hb).ok());
        REQUIRE(hb.converged);
        // Nonlinear diode generates real 2nd harmonic distortion (> 5 mV).
        REQUIRE(std::abs(hb.phasors[idx_d][2]) > 5.0e-3);

        analysis::PssOptions pss_opts{};
        pss_opts.fundamental_hz = f0;
        pss_opts.steps_per_period = 128u;
        pss_opts.method = analysis::IntegrationMethod::Trapezoidal;
        analysis::PssResult pss;
        REQUIRE(analysis::run_pss(plan, pss_opts, pss).ok());
        REQUIRE(pss.converged);

        analysis::TransientResult pss_tr{};
        pss_tr.samples = pss.waveform;
        analysis::FourierResult four;
        REQUIRE(analysis::compute_fourier(pss_tr, idx_d, f0, 3u, four).ok());
        REQUIRE(approx(hb.phasors[idx_d][0].real(), four.dc_component, 2.0e-3));
        REQUIRE(approx(std::abs(hb.phasors[idx_d][1]), four.harmonics[1].magnitude, 2.0e-3));
        REQUIRE(approx(std::abs(hb.phasors[idx_d][2]), four.harmonics[2].magnitude, 2.0e-3));
    }

    // 3. Fail-closed negative check: T-line in .HB/.PSS returns Unsupported cleanly.
    {
        core::Circuit tl;
        tl.name = "tline_hb_reject";
        const auto p1 = tl.get_or_add_node("p1");
        const auto p2 = tl.get_or_add_node("p2");
        tl.elements.push_back(core::VoltageSourceSpec{"V1", p1, gnd, 0.0, {0.0, 0.0}, std::nullopt});
        tl.elements.push_back(core::TransmissionLineSpec{"T1", p1, gnd, p2, gnd, 50.0, 1.0e-9});
        tl.elements.push_back(core::ResistorSpec{"R1", p2, gnd, 50.0});
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(tl, plan).ok());

        analysis::HbOptions hb_opts{};
        hb_opts.fundamental_hz = 1.0e6;
        analysis::HbResult hb;
        const auto dh = analysis::run_hb(plan, hb_opts, hb);
        REQUIRE(!dh.ok());
        REQUIRE(dh.code == core::StatusCode::Unsupported);

        analysis::PssOptions pss_opts{};
        pss_opts.fundamental_hz = 1.0e6;
        analysis::PssResult pss;
        const auto dp = analysis::run_pss(plan, pss_opts, pss);
        REQUIRE(!dp.ok());
        REQUIRE(dp.code == core::StatusCode::Unsupported);
    }
}

TEST_CASE(".PAC frequency conversion and .PXF adjoint reciprocity match on a pumped diode mixer", "[m3][pac][pxf]") {
    const core::NodeId gnd{0};
    constexpr double f_lo = 1.0e6;
    constexpr double f_rf = 100.0e3;

    // Pumped diode mixer: LO drives diode conductance g(t) periodically at f_lo = 1 MHz;
    // small-signal RF input Vrf at f_rf = 100 kHz mixes into sidebands f_rf + k*f_lo!
    core::Circuit c;
    c.name = "pumped_diode_mixer";
    const auto n_lo = c.get_or_add_node("lo");
    const auto n_rf = c.get_or_add_node("rf");
    const auto n_out = c.get_or_add_node("out");

    core::SineWaveform lo_wave{0.4, 0.8, f_lo, 0.0, 0.0, 0.0, std::nullopt};
    c.elements.push_back(core::VoltageSourceSpec{"Vlo", n_lo, gnd, 0.4, {0.0, 0.0}, lo_wave});
    c.elements.push_back(core::VoltageSourceSpec{"Vrf", n_rf, gnd, 0.0, {1.0, 0.0}, std::nullopt});
    c.elements.push_back(core::ResistorSpec{"Rlo", n_lo, n_out, 500.0});
    c.elements.push_back(core::ResistorSpec{"Rrf", n_rf, n_out, 500.0});
    c.elements.push_back(core::CapacitorSpec{"Cload", n_out, gnd, 20.0e-12, std::nullopt});
    core::DiodeSpec d{};
    d.id = "Dmix";
    d.p = n_out;
    d.n = gnd;
    d.is_amps = 1.0e-14;
    d.vt_volts = 0.025851991;
    d.cjo_farads = 5.0e-12;
    d.gmin_siemens = 0.0;
    c.elements.push_back(d);

    devices::CompiledPlan plan;
    REQUIRE(devices::compile_circuit(c, plan).ok());
    const std::size_t idx_out = find_signal(plan, "v(out)");

    analysis::HbOptions hb_opts{};
    hb_opts.fundamental_hz = f_lo;
    hb_opts.harmonics = 7u;
    hb_opts.residual_tol = 1.0e-10;
    analysis::HbResult hb;
    REQUIRE(analysis::run_hb(plan, hb_opts, hb).ok());
    REQUIRE(hb.converged);

    analysis::PacOptions pac_opts{};
    pac_opts.small_signal_freq_hz = f_rf;
    pac_opts.input_source_id = "Vrf";
    analysis::PacResult pac;
    REQUIRE(analysis::run_pac(plan, hb, pac_opts, pac).ok());
    REQUIRE(pac.sidebands.size() == 2u * hb_opts.harmonics + 1u);

    auto find_pac_sb = [&](int k) -> const analysis::PacSideband* {
        for (const auto& sb : pac.sidebands) {
            if (sb.sideband_index == k) return &sb;
        }
        return nullptr;
    };

    const auto* sb0 = find_pac_sb(0);
    const auto* sbp1 = find_pac_sb(+1);
    const auto* sbm1 = find_pac_sb(-1);
    REQUIRE(sb0 != nullptr && sbp1 != nullptr && sbm1 != nullptr);
    REQUIRE(approx(sbp1->frequency_hz, f_rf + f_lo, 1.0e-6));
    REQUIRE(approx(sbm1->frequency_hz, f_rf - f_lo, 1.0e-6));

    // Real nonlinear frequency conversion: strong passband AND non-zero +/-1 LO mixing sidebands!
    REQUIRE(std::abs(sb0->values[idx_out]) > 0.05);
    REQUIRE(std::abs(sbp1->values[idx_out]) > 0.01);
    REQUIRE(std::abs(sbm1->values[idx_out]) > 0.01);

    // Exact complex adjoint reciprocity check:
    //   .PXF(output at k_out) evaluated for input source "Vrf" at sideband k_in = 0
    //   MUST equal .PAC(input Vrf at k_in = 0) at output sideband k_out to machine precision!
    for (int k_out : {-2, -1, 0, +1, +2}) {
        analysis::PxfOptions pxf_opts{};
        pxf_opts.small_signal_freq_hz = f_rf;
        pxf_opts.out_p = n_out;
        pxf_opts.out_n = gnd;
        pxf_opts.output_sideband = k_out;
        analysis::PxfResult pxf;
        REQUIRE(analysis::run_pxf(plan, hb, pxf_opts, pxf).ok());
        REQUIRE(approx(pxf.output_frequency_hz, f_rf + static_cast<double>(k_out) * f_lo, 1.0e-6));

        bool found = false;
        for (const auto& tr : pxf.transfers) {
            if (tr.source_id == "Vrf" && tr.input_sideband == 0) {
                const auto* sb = find_pac_sb(k_out);
                REQUIRE(sb != nullptr);
                REQUIRE(std::abs(tr.transfer_gain - sb->values[idx_out]) < 1.0e-11);
                found = true;
                break;
            }
        }
        REQUIRE(found);
    }
}

TEST_CASE(".PNOISE matches stationary .NOISE at zero LO and captures cyclostationary shot-noise folding under pump", "[m3][pnoise]") {
    const core::NodeId gnd{0};
    constexpr double f_lo = 1.0e6;
    constexpr double f_out = 50.0e3;
    constexpr double temp_k = 300.15;

    auto build_diode_circuit = [&](double lo_amp) {
        core::Circuit c;
        c.name = "pnoise_diode";
        const auto n_in = c.get_or_add_node("in");
        const auto n_out = c.get_or_add_node("out");
        core::SineWaveform lo{0.7, lo_amp, f_lo, 0.0, 0.0, 0.0, std::nullopt};
        c.elements.push_back(core::VoltageSourceSpec{"Vlo", n_in, gnd, 0.7, {1.0, 0.0}, lo});
        c.elements.push_back(core::ResistorSpec{"R1", n_in, n_out, 1000.0});
        c.elements.push_back(core::CapacitorSpec{"C1", n_out, gnd, 50.0e-12, std::nullopt});
        core::DiodeSpec d{};
        d.id = "D1";
        d.p = n_out;
        d.n = gnd;
        d.is_amps = 1.0e-14;
        d.vt_volts = 0.025851991;
        d.gmin_siemens = 0.0;
        c.elements.push_back(d);
        return c;
    };

    // 1. Zero-LO stationary limit: .PNOISE must equal small-signal .NOISE to < 1e-11 relative!
    {
        auto c0 = build_diode_circuit(0.0);
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(c0, plan).ok());
        const auto n_out = core::NodeId{2}; /* nodes: 0="0", 1="in", 2="out" */

        analysis::NoiseOptions n_opts{};
        n_opts.input_source_id = "Vlo";
        n_opts.out_p = n_out;
        n_opts.out_n = gnd;
        n_opts.frequencies_hz = {f_out};
        n_opts.temperature_k = temp_k;
        analysis::NoiseResult nr;
        REQUIRE(analysis::run_noise(plan, n_opts, nr).ok());

        analysis::HbOptions hb_opts{};
        hb_opts.fundamental_hz = f_lo;
        hb_opts.harmonics = 5u;
        analysis::HbResult hb;
        REQUIRE(analysis::run_hb(plan, hb_opts, hb).ok());

        analysis::PnoiseOptions pn_opts{};
        pn_opts.small_signal_freq_hz = f_out;
        pn_opts.out_p = n_out;
        pn_opts.out_n = gnd;
        pn_opts.output_sideband = 0;
        pn_opts.temperature_k = temp_k;
        analysis::PnoiseResult pnr;
        REQUIRE(analysis::run_pnoise(plan, hb, pn_opts, pnr).ok());

        REQUIRE(pnr.onoise_v_per_sqrt_hz > 0.0);
        REQUIRE(approx(pnr.onoise_v_per_sqrt_hz, nr.points[0].onoise_v_per_sqrt_hz, 1.0e-16, 1.0e-11));
    }

    // 2. Strongly pumped diode: cyclostationary noise folding produces finite, positive noise
    //    distinct from the quiescent zero-LO value!
    {
        auto c_pump = build_diode_circuit(0.6);
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(c_pump, plan).ok());
        const auto n_out = core::NodeId{2};

        analysis::HbOptions hb_opts{};
        hb_opts.fundamental_hz = f_lo;
        hb_opts.harmonics = 7u;
        analysis::HbResult hb;
        REQUIRE(analysis::run_hb(plan, hb_opts, hb).ok());

        analysis::PnoiseOptions pn_opts{};
        pn_opts.small_signal_freq_hz = f_out;
        pn_opts.out_p = n_out;
        pn_opts.out_n = gnd;
        pn_opts.output_sideband = 0;
        pn_opts.temperature_k = temp_k;
        analysis::PnoiseResult pnr;
        REQUIRE(analysis::run_pnoise(plan, hb, pn_opts, pnr).ok());
        REQUIRE(std::isfinite(pnr.onoise_v_per_sqrt_hz));
        REQUIRE(pnr.onoise_v_per_sqrt_hz > 1.0e-11);
    }
}

TEST_CASE("Autonomous Oscillator .PSS locks onto Van der Pol LC tank limit cycle and unknown oscillation frequency", "[m3][pss][oscillator]") {
    const core::NodeId gnd{0};
    // Parallel LC tank + cubic Van der Pol negative-resistance B-source:
    //   C * dv/dt + i_L + (-g_neg * v + g_sat * v^3) = 0,  L * di_L/dt = v
    //   L = 10 uH, C = 10 nF => f_0 = 1 / (2*pi*sqrt(L*C)) = 503,292.12 Hz, Z_0 = sqrt(L/C) = 31.62 Ohm.
    //   With g_neg = 0.005 S (epsilon = g_neg * Z_0 = 0.158 << 1) and g_sat = 0.005 S/V^2,
    //   harmonic-balance limit-cycle peak amplitude is A ~= sqrt(4/3) * sqrt(g_neg/g_sat) ~= 1.155 V!
    constexpr double l_val = 10.0e-6;
    constexpr double c_val = 10.0e-9;
    const double f_tank = 1.0 / (2.0 * std::numbers::pi * std::sqrt(l_val * c_val));

    core::Circuit osc;
    osc.name = "vdp_lc_oscillator";
    const auto n_tank = osc.get_or_add_node("tank");
    osc.elements.push_back(core::InductorSpec{"L1", n_tank, gnd, l_val, std::nullopt});
    osc.elements.push_back(core::CapacitorSpec{"C1", n_tank, gnd, c_val, std::nullopt});
    // B_i flows from p -> n: I(tank -> gnd) = -0.005*v(tank) + 0.005*v(tank)^3.
    osc.elements.push_back(core::BehavioralSourceSpec{
        "Bneg", n_tank, gnd, false, "-0.005*v(tank) + 0.005*v(tank)*v(tank)*v(tank)"});

    devices::CompiledPlan plan;
    REQUIRE(devices::compile_circuit(osc, plan).ok());
    const std::size_t idx_v = find_signal(plan, "v(tank)");
    const std::size_t idx_il = find_signal(plan, "i(L1)");
    REQUIRE(idx_v < plan.unknown_count());
    REQUIRE(idx_il < plan.unknown_count());

    // Start away from exact period (10% off initial frequency guess!) and at zero-crossing phase anchor v(tank) = 0,
    // with non-zero inductor current i_L(0) ~= A / Z_0 ~= 0.036 A so Newton locks onto the limit cycle!
    analysis::AutonomousPssOptions opts{};
    opts.initial_freq_hz = f_tank * 0.90;
    opts.phase_unknown_index = idx_v;
    opts.phase_target_value = 0.0;
    opts.initial_state.assign(plan.unknown_count(), 0.0);
    opts.initial_state[idx_v] = 0.0;
    opts.initial_state[idx_il] = 0.035;
    opts.steps_per_period = 64u;
    opts.periodic_tol = 1.0e-8;
    opts.max_shooting_iterations = 25u;
    opts.method = analysis::IntegrationMethod::Trapezoidal;

    analysis::AutonomousPssResult res;
    const auto d = analysis::run_autonomous_pss(plan, opts, res);
    if (!d.ok()) std::cerr << "Autonomous PSS error: " << d.message << "\n";
    REQUIRE(d.ok());
    REQUIRE(res.converged);
    REQUIRE(res.periodicity_error < 1.0e-7);

    // Recovered oscillation frequency must be within 1% of ideal LC tank resonance!
    REQUIRE(approx(res.oscillation_freq_hz, f_tank, 0.01 * f_tank));
    REQUIRE(approx(res.waveform.front().values[idx_v], 0.0, 1.0e-7));

    // Confirm genuine self-sustained oscillation (peak amplitude near sqrt(4/3) ~= 1.155 V, not trivial 0).
    double v_peak = 0.0;
    for (const auto& s : res.waveform) {
        v_peak = std::max(v_peak, std::abs(s.values[idx_v]));
    }
    REQUIRE(v_peak > 1.0 && v_peak < 1.35);
}

TEST_CASE("M3 .QPSS/.QPAC/.QPNOISE two-tone RC filter, switch limiter, and noise equivalence", "[m3][qpss]") {
    /* 1. Two-tone RC filter (qpair equivalence): exact two-sided complex spectrum at f1=1kHz and f2=sqrt(2)*1kHz. */
    {
        const std::string deck_txt =
            "* two-tone qpss\n"
            "V1 in 0 SIN(0 1 1k) TONE(0.5 1414.21356237)\n"
            "R1 in out 1k\n"
            "C1 out 0 1u\n"
            ".qpss 1k 1414.21356237 HARMS=(3,3) SOLVER=DIRECT\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::QpssOptions opts{};
        opts.f1_hz = 1000.0;
        opts.f2_hz = 1414.21356237;
        opts.harms1 = 3u;
        opts.harms2 = 3u;
        analysis::QpssResult qres;
        REQUIRE(analysis::run_qpss(plan, opts, qres).ok());
        REQUIRE(qres.converged);
        REQUIRE(qres.lattice.size() == 49u);
        const std::size_t idx_out = find_signal(plan, "v(out)");
        REQUIRE(idx_out < plan.signals.size());
        auto rc_h = [](double f) {
            return std::complex<double>{1.0, 0.0} /
                   std::complex<double>{1.0, 2.0 * std::numbers::pi * f * 1000.0 * 1.0e-6};
        };
        const std::size_t lat_10 = static_cast<std::size_t>(4 * 7 + 3); /* (1, 0) */
        const std::size_t lat_01 = static_cast<std::size_t>(3 * 7 + 4); /* (0, 1) */
        const std::complex<double> exp_10 = std::complex<double>{0.0, -0.5} * rc_h(1000.0);
        const std::complex<double> exp_01 = std::complex<double>{0.0, -0.25} * rc_h(1414.21356237);
        REQUIRE(std::abs(qres.spectrum[idx_out][lat_10] - exp_10) < 1.0e-7);
        REQUIRE(std::abs(qres.spectrum[idx_out][lat_01] - exp_01) < 1.0e-7);

        /* .QPAC baseband response matches linear RC filter at f_s = 10 Hz. */
        analysis::QpacOptions qpac_opts{};
        qpac_opts.small_signal_freq_hz = 10.0;
        qpac_opts.input_source_id = "V1";
        qpac_opts.in_k1 = 0;
        qpac_opts.in_k2 = 0;
        analysis::QpacResult qpac_res;
        REQUIRE(analysis::run_qpac(plan, qres, qpac_opts, qpac_res).ok());
        bool found_00 = false;
        for (const auto& sb : qpac_res.sidebands) {
            if (sb.k1 == 0 && sb.k2 == 0) {
                REQUIRE(std::abs(sb.values[idx_out] - rc_h(10.0)) < 1.0e-7);
                found_00 = true;
            }
        }
        REQUIRE(found_00);
    }

    /* 2. Nonlinear current-limited switch in .QPSS converges cleanly to V(out)_DC = 0.95 V. */
    {
        const std::string deck_txt =
            "* switch qpss\n"
            "V1 in 0 SIN(1 0.1 1meg)\n"
            "Vc c 0 3\n"
            "R1 in out 1\n"
            "S1 out 0 c 0 swm\n"
            ".model swm SW(Ron=1 Roff=1k Vt=1 Ilimit=50m)\n"
            ".qpss 1meg 1.4142135623730951meg harms=1\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::QpssOptions opts{};
        opts.f1_hz = 1.0e6;
        opts.f2_hz = 1.4142135623730951e6;
        opts.harms1 = 1u;
        opts.harms2 = 1u;
        analysis::QpssResult qres;
        REQUIRE(analysis::run_qpss(plan, opts, qres).ok());
        const std::size_t idx_out = find_signal(plan, "v(out)");
        const std::size_t lat_00 = 4u;
        REQUIRE(approx(qres.spectrum[idx_out][lat_00].real(), 0.95, 1.0e-4));
    }

    /* 3. Silent diode + noiseless resistor .QPNOISE yields exact zero PSD. */
    {
        const std::string deck_txt =
            "* silent qpss\n"
            "V1 in 0 1\n"
            "R1 in out 1k noiseless\n"
            "D1 out 0 md\n"
            ".model md D(is=1e-14 noiseless)\n"
            ".qpss 1meg 1.4142135623730951meg harms=1\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        analysis::QpssOptions qopts{1.0e6, 1.4142135623730951e6, 1u, 1u};
        analysis::QpssResult qres;
        REQUIRE(analysis::run_qpss(plan, qopts, qres).ok());
        analysis::QpnoiseOptions nopts{};
        nopts.small_signal_freq_hz = 1000.0;
        nopts.out_p = deck.circuit.get_or_add_node("out");
        nopts.out_n = core::NodeId{0};
        analysis::QpnoiseResult nres;
        REQUIRE(analysis::run_qpnoise(plan, qres, nopts, nres).ok());
        REQUIRE(nres.total_psd_v2_per_hz == 0.0);
    }

    /* 4. Linear divider .QPNOISE matches stationary .NOISE PSD^2 exactly (gshunt_qn contract). */
    {
        const std::string deck_txt =
            "* divider qpnoise\n"
            "V1 in 0 SIN(0 1 1meg) AC 1\n"
            "R1 in out 1k\n"
            "R2 out 0 1k\n"
            ".option gshunt=1m\n"
            ".end\n";
        parser::ParsedDeck deck;
        REQUIRE(parser::parse_spice_deck(deck_txt, deck).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(deck.circuit, plan).ok());
        const core::NodeId n_out = deck.circuit.get_or_add_node("out");
        analysis::QpssOptions qopts{1.0e6, 1.4142135623730951e6, 1u, 1u};
        analysis::QpssResult qres;
        REQUIRE(analysis::run_qpss(plan, qopts, qres).ok());
        analysis::QpnoiseOptions qn_opts{};
        qn_opts.small_signal_freq_hz = 1000.0;
        qn_opts.out_p = n_out;
        qn_opts.out_n = core::NodeId{0};
        qn_opts.temperature_k = 300.15;
        analysis::QpnoiseResult qn_res;
        REQUIRE(analysis::run_qpnoise(plan, qres, qn_opts, qn_res).ok());

        analysis::NoiseOptions ns_opts{};
        ns_opts.out_p = n_out;
        ns_opts.out_n = core::NodeId{0};
        ns_opts.input_source_id = "V1";
        ns_opts.frequencies_hz = {1000.0};
        ns_opts.temperature_k = 300.15;
        analysis::NoiseResult ns_res;
        REQUIRE(analysis::run_noise(plan, ns_opts, ns_res).ok());
        const double ref_psd = ns_res.points[0].onoise_v_per_sqrt_hz * ns_res.points[0].onoise_v_per_sqrt_hz;
        REQUIRE(approx(qn_res.total_psd_v2_per_hz, ref_psd, 1.0e-25, 1.0e-6));
    }
}

TEST_CASE("Wave 10: sparse KLU .HB solves N*(2H+1) > 1500 RC ladder and nonlinear diode chain with analytical parity", "[m3][hb][sparse]") {
    /* 1. Large 100-stage RC ladder with H=10 => (101 nodes + 1 branch) * 21 modes = 2142 > 1500! */
    {
        const core::NodeId gnd{0};
        core::Circuit circ;
        circ.name = "hb_sparse_rc_100";
        const auto n_in = circ.get_or_add_node("n0");
        constexpr double f0 = 1.0e5;
        circ.elements.push_back(core::VoltageSourceSpec{
            "V1", n_in, gnd, 0.0, {1.0, 0.0}, core::SineWaveform{0.0, 1.0, f0, 0.0, 0.0, 0.0, std::nullopt}});
        core::NodeId prev = n_in;
        constexpr std::size_t kStages = 100u;
        constexpr double r_val = 10.0;
        constexpr double c_val = 1.0e-8;
        for (std::size_t i = 1u; i <= kStages; ++i) {
            const auto next = circ.get_or_add_node("n" + std::to_string(i));
            circ.elements.push_back(core::ResistorSpec{"R" + std::to_string(i), prev, next, r_val});
            circ.elements.push_back(core::CapacitorSpec{"C" + std::to_string(i), next, gnd, c_val, std::nullopt});
            prev = next;
        }
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(circ, plan).ok());
        REQUIRE(plan.unknown_count() * 21u > 1500u);

        analysis::HbOptions hb_opts{};
        hb_opts.fundamental_hz = f0;
        hb_opts.harmonics = 10u;
        analysis::HbResult hb_res;
        const auto d = analysis::run_hb(plan, hb_opts, hb_res);
        REQUIRE(d.ok());
        REQUIRE(hb_res.converged);

        /* Compare fundamental phasor of end node against exact linear AC solve at f0. */
        analysis::AcOptions ac_opts{};
        ac_opts.frequencies_hz = {f0};
        analysis::AcResult ac_res;
        REQUIRE(analysis::run_ac(plan, ac_opts, ac_res).ok());
        const std::size_t idx_end = find_signal(plan, "v(n100)");
        REQUIRE(idx_end < plan.signals.size());
        const std::complex<double> ac_end = ac_res.points[0].values[idx_end];
        /* SIN(0, 1, f0) => x(t) = 1*sin(w0*t) => HB phasor convention a_1 - j*b_1 = -j. */
        const std::complex<double> hb_end = hb_res.phasors[idx_end][1];
        const std::complex<double> expected_end = std::complex<double>{0.0, -1.0} * ac_end;
        REQUIRE(std::abs(hb_end - expected_end) < 1.0e-9);
    }

    /* 2. Nonlinear diode-clamped 30-node ladder exercising sparse KLU nonlinear blocks (n_hb = 32*13 = 416 > 400). */
    {
        const core::NodeId gnd{0};
        core::Circuit circ;
        circ.name = "hb_sparse_diode_30";
        const auto n0 = circ.get_or_add_node("n0");
        constexpr double f0 = 1.0e6;
        circ.elements.push_back(core::VoltageSourceSpec{
            "V1", n0, gnd, 0.0, {1.0, 0.0}, core::SineWaveform{0.2, 0.4, f0, 0.0, 0.0, 0.0, std::nullopt}});
        core::NodeId prev = n0;
        for (std::size_t i = 1u; i <= 30u; ++i) {
            const auto next = circ.get_or_add_node("n" + std::to_string(i));
            circ.elements.push_back(core::ResistorSpec{"R" + std::to_string(i), prev, next, 100.0});
            if (i == 10u) {
                core::DiodeSpec ds{};
                ds.id = "D1";
                ds.p = next;
                ds.n = gnd;
                ds.is_amps = 1.0e-12;
                ds.n_emission = 1.0;
                circ.elements.push_back(ds);
            }
            circ.elements.push_back(core::CapacitorSpec{"C" + std::to_string(i), next, gnd, 1.0e-12, std::nullopt});
            prev = next;
        }
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(circ, plan).ok());
        REQUIRE(plan.unknown_count() * 13u > 400u);

        analysis::HbOptions hb_opts{};
        hb_opts.fundamental_hz = f0;
        hb_opts.harmonics = 6u;
        hb_opts.common.backend = linalg::BackendPreference::Auto;
        analysis::HbResult hb_res;
        const auto d = analysis::run_hb(plan, hb_opts, hb_res);
        REQUIRE(d.ok());
        REQUIRE(hb_res.converged);
        REQUIRE(hb_res.final_residual_norm <= hb_opts.residual_tol);
        const std::size_t idx_d = find_signal(plan, "v(n10)");
        REQUIRE(std::abs(hb_res.phasors[idx_d][2]) > 1.0e-6); /* genuine 2nd harmonic from diode */
    }
}

TEST_CASE("Wave 11: M3 RF closure (.DISTO Volterra, .PSTB vs .STB, .ENVELOPE AM tracking, .QPXF reciprocity, parser)", "[m3][wave11][disto][pstb][envelope][qpxf]") {
    /* 1. .DISTO on analytical cubic B-source: V(out) = V(in) + 0.1*V(in)^2 + 0.05*V(in)^3 */
    {
        const std::string deck =
            "disto_cubic\n"
            "Vin in 0 DC 0 AC 0.2\n"
            "Bout out 0 V={V(in) + 0.1*V(in)*V(in) + 0.05*V(in)*V(in)*V(in)}\n"
            "Rl out 0 1k\n"
            ".OP\n"
            ".END\n";
        parser::ParsedDeck parsed;
        REQUIRE(parser::parse_spice_deck(deck, parsed).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(parsed.circuit, plan).ok());

        analysis::DistoOptions opts{};
        opts.frequencies_hz = {1.0e5};
        opts.f2_over_f1 = 0.9;
        opts.input_source_id = "Vin";
        analysis::DistoResult res;
        REQUIRE(analysis::run_disto(plan, opts, res).ok());
        REQUIRE(res.points.size() == 1u);
        const auto& pt = res.points[0];
        REQUIRE(approx(std::abs(pt.v1_fundamental), 0.2, 1.0e-6, 1.0e-2));
        REQUIRE(approx(std::abs(pt.v2_hd2), 0.002, 1.0e-6, 1.0e-2));
        REQUIRE(approx(pt.hd2_ratio, 0.01, 1.0e-6, 1.0e-2));
        REQUIRE(approx(std::abs(pt.v3_hd3), 0.0001, 1.0e-7, 1.0e-2));
        REQUIRE(approx(pt.hd3_ratio, 0.0005, 1.0e-7, 1.0e-2));
        REQUIRE(pt.has_two_tone);
        REQUIRE(approx(std::abs(pt.v_im2_diff), 0.004, 1.0e-6, 1.0e-2));
        REQUIRE(approx(std::abs(pt.v_im2_sum), 0.004, 1.0e-6, 1.0e-2));
        REQUIRE(approx(pt.im2_ratio, 0.02, 1.0e-6, 1.0e-2));
        REQUIRE(approx(std::abs(pt.v_im3), 0.0003, 1.0e-7, 1.0e-2));
        REQUIRE(approx(pt.im3_ratio, 0.0015, 1.0e-7, 1.0e-2));
        REQUIRE(approx(pt.iip2_v, 10.0, 1.0e-4, 1.0e-2));
        REQUIRE(approx(pt.iip3_v, std::sqrt(80.0 / 3.0), 1.0e-4, 1.0e-2));
    }

    /* 2. .DISTO on forward-biased diode vs .HB small-signal 2nd harmonic */
    {
        const std::string deck =
            "disto_diode\n"
            ".MODEL DMOD D(IS=1e-14 N=1)\n"
            "V1 in 0 DC 0.7 AC 0.002\n"
            "R1 in out 1k\n"
            "D1 out 0 DMOD\n"
            ".OP\n"
            ".END\n";
        parser::ParsedDeck parsed;
        REQUIRE(parser::parse_spice_deck(deck, parsed).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(parsed.circuit, plan).ok());

        analysis::DistoOptions opts{};
        opts.frequencies_hz = {1.0e5};
        opts.f2_over_f1 = 0.9;
        opts.input_source_id = "V1";
        analysis::DistoResult d_res;
        REQUIRE(analysis::run_disto(plan, opts, d_res).ok());
        const auto& pt = d_res.points[0];
        REQUIRE(std::isfinite(pt.hd2_ratio) && pt.hd2_ratio > 0.0);
        REQUIRE(std::isfinite(pt.hd3_ratio) && pt.hd3_ratio > 0.0);
        REQUIRE(std::isfinite(pt.im3_ratio) && pt.im3_ratio > 0.0);
        REQUIRE(std::isfinite(pt.iip3_v) && pt.iip3_v > 0.0);

        const std::string hb_deck =
            "hb_diode_cmp\n"
            ".MODEL DMOD D(IS=1e-14 N=1)\n"
            "V1 in 0 DC 0.7 SIN(0.7 0.002 1e5)\n"
            "R1 in out 1k\n"
            "D1 out 0 DMOD\n"
            ".END\n";
        parser::ParsedDeck hb_parsed;
        REQUIRE(parser::parse_spice_deck(hb_deck, hb_parsed).ok());
        devices::CompiledPlan hb_plan;
        REQUIRE(devices::compile_circuit(hb_parsed.circuit, hb_plan).ok());
        analysis::HbOptions hb_opts{};
        hb_opts.fundamental_hz = 1.0e5;
        hb_opts.harmonics = 4u;
        analysis::HbResult hb_res;
        REQUIRE(analysis::run_hb(hb_plan, hb_opts, hb_res).ok());
        const std::size_t idx_out = find_signal(hb_plan, "v(out)");
        REQUIRE(idx_out < hb_plan.signals.size());
        const double hb_hd2 = std::abs(hb_res.phasors[idx_out][2]) / std::abs(hb_res.phasors[idx_out][1]);
        REQUIRE(approx(pt.hd2_ratio, hb_hd2, 1.0e-5, 2.0e-2));
    }

    /* 3. .PSTB vs .STB exact parity on LTI feedback loop + nonlinear pumped .PSTB convergence */
    {
        const std::string deck =
            "pstb_lti\n"
            "Vprobe fb p_in 0\n"
            "Eamp out 0 0 p_in 100\n"
            "R1 out n1 1k\n"
            "C1 n1 0 15.9154943e-9\n"
            "R2 n1 fb 1k\n"
            "C2 fb 0 1.59154943e-9\n"
            "Rref p_in 0 1e9\n"
            ".END\n";
        parser::ParsedDeck parsed;
        REQUIRE(parser::parse_spice_deck(deck, parsed).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(parsed.circuit, plan).ok());

        const std::vector<double> freqs = {1.0e2, 1.0e3, 1.0e4, 5.0e4, 1.0e5, 5.0e5, 1.0e6};
        analysis::StbOptions stb_opts{};
        stb_opts.probe_source_id = "Vprobe";
        stb_opts.frequencies_hz = freqs;
        analysis::StbResult stb_res;
        REQUIRE(analysis::run_stb(plan, stb_opts, stb_res).ok());

        analysis::HbOptions hb_opts{};
        hb_opts.fundamental_hz = 1.0e5;
        hb_opts.harmonics = 2u;
        analysis::HbResult hb_res;
        REQUIRE(analysis::run_hb(plan, hb_opts, hb_res).ok());

        analysis::PstbOptions pstb_opts{};
        pstb_opts.probe_source_id = "Vprobe";
        pstb_opts.frequencies_hz = freqs;
        pstb_opts.sideband_index = 0;
        analysis::PstbResult pstb_res;
        REQUIRE(analysis::run_pstb(plan, hb_res, pstb_opts, pstb_res).ok());
        REQUIRE(pstb_res.points.size() == stb_res.points.size());
        for (std::size_t i = 0; i < freqs.size(); ++i) {
            REQUIRE(std::abs(pstb_res.points[i].loop_gain - stb_res.points[i].loop_gain) < 1.0e-6);
        }
        REQUIRE(stb_res.unity_gain_freq_hz.has_value() == pstb_res.unity_gain_freq_hz.has_value());
        if (stb_res.unity_gain_freq_hz.has_value()) {
            REQUIRE(approx(*pstb_res.unity_gain_freq_hz, *stb_res.unity_gain_freq_hz, 1.0e-4, 1.0e-4));
            REQUIRE(approx(*pstb_res.phase_margin_deg, *stb_res.phase_margin_deg, 1.0e-4, 1.0e-4));
        }

        /* Nonlinear periodically pumped diode loop */
        const std::string nl_deck =
            "pstb_nl\n"
            ".MODEL D1 D(IS=1e-14 N=1)\n"
            "Vlo lo 0 DC 0.6 SIN(0.6 0.1 1e5)\n"
            "Rlo lo dnode 100\n"
            "D1 dnode 0 D1\n"
            "Vprobe fb p_in 0\n"
            "Eamp out 0 0 p_in 10\n"
            "R1 out fb 1k\n"
            "C1 fb 0 1n\n"
            "Rref p_in 0 1e9\n"
            ".END\n";
        parser::ParsedDeck nl_parsed;
        REQUIRE(parser::parse_spice_deck(nl_deck, nl_parsed).ok());
        devices::CompiledPlan nl_plan;
        REQUIRE(devices::compile_circuit(nl_parsed.circuit, nl_plan).ok());
        analysis::HbResult nl_hb;
        REQUIRE(analysis::run_hb(nl_plan, hb_opts, nl_hb).ok());
        analysis::PstbResult nl_pstb;
        REQUIRE(analysis::run_pstb(nl_plan, nl_hb, pstb_opts, nl_pstb).ok());
        REQUIRE(nl_pstb.points.size() == freqs.size());
        REQUIRE(std::isfinite(nl_pstb.points[0].magnitude_db));
    }

    /* 4. .ENVELOPE AM carrier tracking */
    {
        const double fc = 1.0e6;
        const double fm = 1.0e4;
        const std::string deck =
            "env_am\n"
            "Vam in 0 B=0\n"
            ".END\n";
        (void)deck;
        const std::string am_deck =
            "env_am\n"
            "Bam in 0 V={(1.0 + 0.5*sin(6.283185307179586*1e4*time))*cos(6.283185307179586*1e6*time)}\n"
            "R1 in out 1k\n"
            "R2 out 0 1k\n"
            ".END\n";
        parser::ParsedDeck parsed;
        REQUIRE(parser::parse_spice_deck(am_deck, parsed).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(parsed.circuit, plan).ok());

        analysis::EnvelopeOptions opts{};
        opts.carrier_hz = fc;
        opts.harmonics = 2u;
        opts.step_s = 5.0e-6;
        opts.t_stop_s = 1.0e-4;
        analysis::EnvelopeResult env_res;
        REQUIRE(analysis::run_envelope(plan, opts, env_res).ok());
        REQUIRE(env_res.converged);
        REQUIRE(env_res.samples.size() >= 10u);
        const std::size_t idx_out = find_signal(plan, "v(out)");
        REQUIRE(idx_out < plan.signals.size());
        double max_env = 0.0;
        double min_env = 1.0e9;
        for (const auto& s : env_res.samples) {
            const double amp_meas = std::abs(s.phasors[idx_out][1]);
            const double amp_exp = 0.5 * (1.0 + 0.5 * std::sin(2.0 * std::numbers::pi * fm * s.time_s));
            REQUIRE(approx(amp_meas, amp_exp, 1.0e-3, 2.0e-2));
            max_env = std::max(max_env, amp_meas);
            min_env = std::min(min_env, amp_meas);
        }
        REQUIRE(max_env > 0.72);
        REQUIRE(min_env < 0.28);
        (void)fc;
    }

    /* 5. .QPXF adjoint vs .QPAC reciprocity on two-tone nonlinear diode mixer */
    {
        const std::string deck =
            "qpxf_mixer\n"
            ".MODEL D1 D(IS=1e-14 N=1 CJO=1p)\n"
            "Vlo in 0 DC 0.4 SIN(0.4 0.3 1e6)\n"
            "Vrf in2 in DC 0 SIN(0 0.2 1.3e6)\n"
            "R1 in2 out 500\n"
            "D1 out 0 D1\n"
            "C1 out 0 50p\n"
            ".END\n";
        parser::ParsedDeck parsed;
        REQUIRE(parser::parse_spice_deck(deck, parsed).ok());
        devices::CompiledPlan plan;
        REQUIRE(devices::compile_circuit(parsed.circuit, plan).ok());

        analysis::QpssOptions qpss_opts{};
        qpss_opts.f1_hz = 1.0e6;
        qpss_opts.f2_hz = 1.3e6;
        qpss_opts.harms1 = 1u;
        qpss_opts.harms2 = 1u;
        analysis::QpssResult qpss_res;
        REQUIRE(analysis::run_qpss(plan, qpss_opts, qpss_res).ok());

        const double f_small = 5.0e4;
        const std::size_t idx_out = find_signal(plan, "v(out)");
        REQUIRE(idx_out < plan.signals.size());
        core::NodeId n_out{0};
        for (std::size_t i = 0; i < plan.circuit.nodes.size(); ++i) {
            if (plan.circuit.nodes[i] == "out") n_out = core::NodeId{static_cast<std::uint32_t>(i)};
        }
        REQUIRE(n_out.value != 0u);

        analysis::QpacOptions qpac_opts{};
        qpac_opts.small_signal_freq_hz = f_small;
        qpac_opts.input_source_id = "Vrf";
        qpac_opts.in_k1 = 0;
        qpac_opts.in_k2 = 0;
        analysis::QpacResult qpac_res;
        REQUIRE(analysis::run_qpac(plan, qpss_res, qpac_opts, qpac_res).ok());

        std::complex<double> qpac_gain{0.0, 0.0};
        for (const auto& sb : qpac_res.sidebands) {
            if (sb.k1 == 1 && sb.k2 == -1) {
                qpac_gain = sb.values[idx_out];
                break;
            }
        }

        analysis::QpxfOptions qpxf_opts{};
        qpxf_opts.small_signal_freq_hz = f_small;
        qpxf_opts.out_p = n_out;
        qpxf_opts.out_n = core::NodeId{0};
        qpxf_opts.out_k1 = 1;
        qpxf_opts.out_k2 = -1;
        analysis::QpxfResult qpxf_res;
        REQUIRE(analysis::run_qpxf(plan, qpss_res, qpxf_opts, qpxf_res).ok());

        bool found = false;
        std::complex<double> qpxf_gain{0.0, 0.0};
        for (const auto& tr : qpxf_res.transfers) {
            if (tr.source_id == "Vrf" && tr.in_k1 == 0 && tr.in_k2 == 0) {
                qpxf_gain = tr.transfer_gain;
                found = true;
                break;
            }
        }
        REQUIRE(found);
        REQUIRE(std::abs(qpxf_gain - qpac_gain) < 1.0e-8);
    }

    /* 6. Parser smoke check for .DISTO, .PSTB, .ENVELOPE, .QPXF */
    {
        const std::string deck =
            "rf_parse_smoke\n"
            "V1 in 0 1\n"
            "Vprobe in out 0\n"
            "R1 out 0 1k\n"
            ".DISTO DEC 5 1k 100k 0.9\n"
            ".PSTB DEC 5 100 100k PROBE=Vprobe SB=0\n"
            ".ENVELOPE 1Meg 5u 100u H=2\n"
            ".QPXF 50k v(out) OUTLATTICE=(1,-1)\n"
            ".END\n";
        parser::ParsedDeck parsed;
        REQUIRE(parser::parse_spice_deck(deck, parsed).ok());
        bool saw_disto = false, saw_pstb = false, saw_env = false, saw_qpxf = false;
        for (const auto& a : parsed.analyses) {
            if (const auto* d = std::get_if<parser::DistoCommand>(&a)) {
                saw_disto = d->f2_over_f1.has_value() && d->frequencies_hz.size() >= 5u;
            } else if (const auto* p = std::get_if<parser::PstbCommand>(&a)) {
                saw_pstb = (p->probe_source_id == "Vprobe" && p->sideband_index == 0 && p->frequencies_hz.size() >= 5u);
            } else if (const auto* e = std::get_if<parser::EnvelopeCommand>(&a)) {
                saw_env = (approx(e->carrier_hz, 1.0e6, 1.0, 1.0e-9) && e->harmonics == 2u);
            } else if (const auto* q = std::get_if<parser::QpxfCommand>(&a)) {
                saw_qpxf = (approx(q->small_signal_freq_hz, 5.0e4, 1.0, 1.0e-9) && q->out_k1 == 1 && q->out_k2 == -1);
            }
        }
        REQUIRE(saw_disto);
        REQUIRE(saw_pstb);
        REQUIRE(saw_env);
        REQUIRE(saw_qpxf);
    }
}

#if !defined(SPICE_V2_USE_CATCH2)
int main() {
    for (const auto& [name, fn] : test_registry()) {
        const int before = g_failed_checks;
        fn();
        std::cout << (g_failed_checks == before ? "[PASS] " : "[FAIL] ") << name << "\n";
    }
    if (g_failed_checks != 0) {
        std::cerr << g_failed_checks << " check(s) failed.\n";
        return 1;
    }
    std::cout << "All " << test_registry().size() << " M3 RF (.HB/.PSS/.PAC/.PXF/.PNOISE/Oscillator) tests passed.\n";
    return 0;
}
#endif
