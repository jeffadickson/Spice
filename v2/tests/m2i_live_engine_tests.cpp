#include "analysis/live_session.hpp"
#include "parser/spice_parser.hpp"
#include "spice/capi.h"

#include <cmath>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

int failures = 0;

void expect_true(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        ++failures;
    }
}

void expect_near(double actual, double expected, double tol, const char* msg) {
    if (!std::isfinite(actual) || std::abs(actual - expected) > tol) {
        std::cerr << "FAIL: " << msg << " (actual=" << actual << ", expected=" << expected
                  << ", tol=" << tol << ")\n";
        ++failures;
    }
}

spice::core::Circuit parse_or_die(const char* deck_text) {
    spice::parser::ParsedDeck deck{};
    spice::parser::ParseOptions popts{};
    auto d = spice::parser::parse_spice_deck(deck_text, deck, popts);
    expect_true(d.ok(), ("parse failed: " + d.message).c_str());
    return std::move(deck.circuit);
}

void test_live_matches_batch_transient() {
    const char* netlist = R"(
* RC step response
V1 in 0 PULSE(0 5 0 1u 1u 10m 20m)
R1 in out 1k
C1 out 0 1u
.end
)";
    auto ckt = parse_or_die(netlist);
    spice::devices::CompiledPlan plan{};
    expect_true(spice::devices::compile_circuit(ckt, plan, 4096).ok(), "compile RC");

    spice::analysis::TransientOptions topts{};
    topts.step_s = 10.0e-6;
    topts.stop_s = 1.0e-3;
    topts.method = spice::analysis::IntegrationMethod::BackwardEuler;
    topts.common.enable_audits = false;
    spice::analysis::TransientResult batch{};
    expect_true(spice::analysis::run_transient(plan, topts, batch).ok(), "batch transient RC");

    spice::analysis::LiveSession live{};
    spice::analysis::LiveSessionOptions lopts{};
    lopts.method = spice::analysis::IntegrationMethod::BackwardEuler;
    lopts.common.enable_audits = false;
    expect_true(live.initialize(ckt, lopts).ok(), "live initialize RC");

    /* Run 100 steps in 4 chunks of 25 steps each to prove chunked == batch. */
    std::vector<double> live_out;
    for (int chunk_idx = 0; chunk_idx < 4; ++chunk_idx) {
        spice::analysis::LiveChunkResult chunk{};
        expect_true(live.step_chunk(10.0e-6, 25, chunk).ok(), "live step_chunk RC");
        expect_true(chunk.samples.size() == 25u, "chunk sample count");
        for (const auto& s : chunk.samples) {
            /* Node 'out' is index 1 (in=0, out=1). */
            live_out.push_back(s.values[1]);
        }
    }

    expect_near(live.current_time_s(), 1.0e-3, 1.0e-12, "live end time == 1ms");
    expect_true(batch.samples.size() >= 101u, "batch has >= 101 samples");
    const double batch_final = batch.samples.back().values[1];
    const double live_final = live_out.back();
    expect_near(live_final, batch_final, 1.0e-6, "live chunked RC matches batch transient");

    // A series RC has identical branch currents by KCL, including immediately
    // after a change in step size. Compare independently reported components.
    spice::analysis::LiveSession scope{};
    lopts.method = spice::analysis::IntegrationMethod::Bdf2;
    expect_true(scope.initialize(ckt, lopts).ok(), "BDF2 scope initialization");
    spice::analysis::LiveChunkResult frame{};
    expect_true(scope.step_chunk(25e-6, 8, frame).ok(), "BDF2 first frame");
    expect_true(scope.step_chunk(12e-6, 1, frame).ok(), "BDF2 changed step");
    const auto& parts = frame.power_ledger.components;
    expect_true(parts.size() == 3 && parts[1].kind == "R" && parts[2].kind == "C", "RC ledger order");
    expect_near(parts[2].current_a, parts[1].current_a, 1e-12, "BDF2 capacitor current satisfies KCL");

    spice::analysis::LiveSession fast{};
    expect_true(fast.initialize(ckt, lopts).ok(), "fast scope initialization");
    expect_true(fast.step_chunk(0.25e-12, 2, frame).ok(), "sub-ps steps accepted");
    expect_near(fast.current_time_s(), 0.5e-12, 1e-24, "sub-ps live time advances");
}

void test_live_hot_swap_preserves_capacitor_voltage_and_inductor_current() {
    /* Charge C1 through R1=1k to ~3.16 V over 1ms (1 tau). */
    const char* deck1 = R"(
* RC charging phase
V1 in 0 5
R1 in out 1k
C1 out 0 1u IC=0
.end
)";
    auto ckt1 = parse_or_die(deck1);
    spice::analysis::LiveSession live{};
    spice::analysis::LiveSessionOptions lopts{};
    lopts.method = spice::analysis::IntegrationMethod::Trapezoidal;
    lopts.startup = spice::analysis::StartupMode::Uic;
    lopts.common.enable_audits = false;
    expect_true(live.initialize(ckt1, lopts).ok(), "live init UIC RC");

    spice::analysis::LiveChunkResult c1{};
    expect_true(live.step_chunk(10.0e-6, 100, c1).ok(), "charge RC 1ms");
    const double v_out_before = c1.samples.back().values[1];
    /* 5 * (1 - exp(-1)) ~= 3.1606 V */
    expect_near(v_out_before, 5.0 * (1.0 - std::exp(-1.0)), 0.05, "RC charged to ~3.16V");

    /* Hot-swap: change V1 from 5V -> 0V and double R1 from 1k -> 2k WITHOUT resetting capacitor voltage! */
    const char* deck2 = R"(
* RC discharging phase after hot-swap edit
V1 in 0 0
R1 in out 2k
C1 out 0 1u IC=0
.end
)";
    auto ckt2 = parse_or_die(deck2);
    spice::analysis::LiveHotSwapReport swap{};
    expect_true(live.hot_swap_circuit(ckt2, swap).ok(), "hot_swap_circuit RC");
    expect_true(swap.preserved_nodes >= 2u, "preserved surviving nodes");
    expect_near(swap.resumed_time_s, 1.0e-3, 1.0e-12, "resumed time preserved");

    /* Step one tiny 1us step: capacitor MUST hold v_out_before (no zero-voltage reset glitch!). */
    spice::analysis::LiveChunkResult c2{};
    expect_true(live.step_chunk(1.0e-6, 1, c2).ok(), "step 1us after hot-swap");
    const double v_after_1us = c2.samples.front().values[1];
    expect_near(v_after_1us, v_out_before * std::exp(-1.0e-6 / 2.0e-3), 0.01, "capacitor voltage preserved continuously");

    /* Verify inductor current preservation across hot-swap as well. */
    const char* rl1 = R"(
* RL ramp
V1 in 0 10
R1 in n1 10
L1 n1 0 10m IC=0
.end
)";
    spice::analysis::LiveSession live_rl{};
    expect_true(live_rl.initialize(parse_or_die(rl1), lopts).ok(), "init RL");
    spice::analysis::LiveChunkResult rl_c1{};
    expect_true(live_rl.step_chunk(10.0e-6, 100, rl_c1).ok(), "ramp RL 1ms");
    /* At t = L/R = 1ms, I(L1) = 1A * (1 - exp(-1)) ~= 0.632A. */
    std::size_t il_idx = 0;
    for (std::size_t k = 0; k < rl_c1.signal_names.size(); ++k) {
        if (rl_c1.signal_names[k] == "I(L1)") il_idx = k;
    }
    const double i_before = rl_c1.samples.back().values[il_idx];
    expect_near(i_before, 1.0 - std::exp(-1.0), 0.03, "inductor current ramped to ~0.632A");

    /* Hot-swap V1 -> 0V (freewheel through R1=10 Ohm): inductor current MUST continue from i_before! */
    const char* rl2 = R"(
V1 in 0 0
R1 in n1 10
L1 n1 0 10m IC=0
.end
)";
    spice::analysis::LiveHotSwapReport swap_rl{};
    expect_true(live_rl.hot_swap_circuit(parse_or_die(rl2), swap_rl).ok(), "hot_swap RL");
    expect_true(swap_rl.preserved_branches >= 1u, "preserved inductor branch current");
    spice::analysis::LiveChunkResult rl_c2{};
    expect_true(live_rl.step_chunk(1.0e-6, 1, rl_c2).ok(), "step 1us after RL hot-swap");
    const double i_after = rl_c2.samples.front().values[il_idx];
    expect_near(i_after, i_before, 0.01, "inductor current preserved continuously across hot-swap");
}

void test_power_ledger_and_auto_timestep_and_capi() {
    /* 10V driving 100 Ohm + 100 Ohm divider: P_src = 0.5W, P_R1 = 0.25W, P_R2 = 0.25W, balance_error == 0. */
    const char* dc_deck = R"(
V1 in 0 10
R1 in out 100
R2 out 0 100
.end
)";
    spice_engine_t* eng = nullptr;
    spice_engine_options_t cfg{};
    cfg.struct_size = sizeof(spice_engine_options_t);
    cfg.abi_major = SPICE_CAPI_ABI_MAJOR;
    cfg.abi_minor = SPICE_CAPI_ABI_MINOR;
    cfg.enable_audits = 0;
    expect_true(spice_engine_create(&cfg, &eng) == SPICE_STATUS_OK, "capi engine create");

    spice_circuit_t* ckt = nullptr;
    expect_true(spice_circuit_parse_spice(eng, dc_deck, nullptr, &ckt) == SPICE_STATUS_OK, "capi parse dc");

    spice_live_session_t* live = nullptr;
    expect_true(
        spice_live_create(eng, ckt, SPICE_BACKEND_AUTO, SPICE_METHOD_TRAPEZOIDAL, SPICE_STARTUP_OP, &live) ==
            SPICE_STATUS_OK,
        "capi live create");

    spice_result_t* chunk_res = nullptr;
    expect_true(spice_live_step(eng, live, 1.0e-4, 5, &chunk_res) == SPICE_STATUS_OK, "capi live step");
    size_t n_samp = 0, n_sig = 0;
    expect_true(spice_result_sample_count(chunk_res, &n_samp) == SPICE_STATUS_OK && n_samp == 5u, "capi 5 samples");
    expect_true(spice_result_signal_count(chunk_res, &n_sig) == SPICE_STATUS_OK && n_sig >= 3u, "capi >=3 signals");
    spice_result_destroy(chunk_res);

    char ledger_json[4096]{};
    expect_true(spice_live_power_ledger_json(live, ledger_json, sizeof(ledger_json)) == SPICE_STATUS_OK, "capi ledger json");
    std::string j(ledger_json);
    expect_true(j.find("\"totalSourcedW\":0.5") != std::string::npos, "ledger sourced == 0.5W");
    expect_true(j.find("\"totalDissipatedW\":0.5") != std::string::npos, "ledger dissipated == 0.5W");
    expect_true(j.find("\"efficiencyPct\":100") != std::string::npos, "ledger efficiency == 100%");

    /* Auto-timestep check on 100 kHz SIN source via C-API. */
    const char* sin_deck = R"(
V1 in 0 SIN(0 1 100k)
R1 in out 1k
C1 out 0 1n
.end
)";
    spice_circuit_t* sin_ckt = nullptr;
    expect_true(spice_circuit_parse_spice(eng, sin_deck, nullptr, &sin_ckt) == SPICE_STATUS_OK, "parse sin");
    double step_s = 0.0, stop_s = 0.0, fastest_s = 0.0;
    int osc_hint = 0;
    char reason[256]{};
    expect_true(
        spice_auto_timestep(eng, sin_ckt, &step_s, &stop_s, &fastest_s, &osc_hint, reason, sizeof(reason)) ==
            SPICE_STATUS_OK,
        "capi auto_timestep");
    /* 100 kHz -> T=10 us -> recommended dt = T/40 = 0.25 us, stop = 5T = 50 us. */
    expect_near(step_s, 0.25e-6, 1.0e-9, "auto_timestep 100kHz dt == 0.25us");
    expect_near(stop_s, 50.0e-6, 1.0e-9, "auto_timestep 100kHz stop == 50us");
    expect_true(std::strstr(reason, "SIN") != nullptr, "auto_timestep reason mentions SIN");

    spice_live_destroy(live);
    spice_circuit_destroy(sin_ckt);
    spice_circuit_destroy(ckt);
    spice_engine_destroy(eng);
}

}  // namespace

void test_live_checkpoint_and_resume_bit_parity() {
    std::cout << "[M2i.4] LiveSession & C-API checkpoint/resume exact parity + fail-closed validation...\n";
    const char* deck_text =
        "* RLC step for checkpoint/resume parity\n"
        "V1 in 0 PULSE(0 5 0 10u 10u 5m 10m)\n"
        "R1 in mid 50\n"
        "L1 mid out 2m\n"
        "C1 out 0 1u\n"
        ".end\n";

    spice::parser::ParsedDeck parsed{};
    auto pd = spice::parser::parse_spice_deck(deck_text, parsed);
    expect_true(pd.ok(), "parse RLC checkpoint deck");

    const double dt = 20e-6;
    spice::analysis::LiveSessionOptions opts{};
    opts.method = spice::analysis::IntegrationMethod::Trapezoidal;
    opts.startup = spice::analysis::StartupMode::OperatingPoint;

    // 1. Uninterrupted 0 -> 2 ms (100 steps)
    spice::analysis::LiveSession full_sess;
    expect_true(full_sess.initialize(parsed.circuit, opts).ok(), "init full_sess");
    spice::analysis::LiveChunkResult full_res{};
    expect_true(full_sess.step_chunk(dt, 100u, full_res).ok(), "step full_sess 100 steps");

    // 2. Split run: 0 -> 1 ms (50 steps) -> save checkpoint -> fresh session -> load -> 1 -> 2 ms (50 steps)
    spice::analysis::LiveSession part1;
    expect_true(part1.initialize(parsed.circuit, opts).ok(), "init part1");
    spice::analysis::LiveChunkResult chunk1{};
    expect_true(part1.step_chunk(dt, 50u, chunk1).ok(), "step part1 50 steps");

    std::string ckpt_json;
    expect_true(part1.save_checkpoint_json(ckpt_json).ok(), "save checkpoint json");
    expect_true(ckpt_json.find("spice-v2.checkpoint.v1") != std::string::npos, "checkpoint schema tag");

    spice::analysis::LiveSession part2;
    expect_true(part2.initialize(parsed.circuit, opts).ok(), "init part2");
    expect_true(part2.load_checkpoint_json(ckpt_json).ok(), "load checkpoint json");
    expect_true(std::abs(part2.current_time_s() - 1.0e-3) < 1e-12, "restored time == 1.0 ms");
    expect_true(part2.total_steps() == part1.total_steps() && part2.total_steps() >= 50u, "restored exact total_steps");

    spice::analysis::LiveChunkResult chunk2{};
    expect_true(part2.step_chunk(dt, 50u, chunk2).ok(), "step part2 50 steps");
    expect_true(std::abs(part2.current_time_s() - 2.0e-3) < 1e-12, "resumed end time == 2.0 ms");

    const auto& x_full = full_res.samples.back().values;
    const auto& x_resumed = chunk2.samples.back().values;
    expect_true(x_full.size() == x_resumed.size(), "same state dimension");
    double max_diff = 0.0;
    for (std::size_t i = 0; i < x_full.size(); ++i) {
        max_diff = std::max(max_diff, std::abs(x_full[i] - x_resumed[i]));
    }
    expect_true(max_diff < 1e-11, "resumed transient matches uninterrupted run to <1e-11");

    // 3. Fail-closed validation on malformed checkpoint
    expect_true(!part2.load_checkpoint_json("{\"schema\":\"wrong\"}").ok(), "reject bad schema");

    // 4. C-API checkpoint save/load round-trip
    spice_engine_options_t cfg{};
    cfg.struct_size = sizeof(spice_engine_options_t);
    cfg.abi_major = SPICE_CAPI_ABI_MAJOR;
    cfg.abi_minor = SPICE_CAPI_ABI_MINOR;
    cfg.enable_audits = 0;
    spice_engine_t* eng = nullptr;
    spice_circuit_t* cir = nullptr;
    spice_live_session_t* s1 = nullptr;
    spice_live_session_t* s2 = nullptr;
    spice_result_t* r1 = nullptr;
    spice_result_t* r2 = nullptr;
    expect_true(spice_engine_create(&cfg, &eng) == SPICE_STATUS_OK, "capi engine create");
    expect_true(spice_circuit_parse_spice(eng, deck_text, nullptr, &cir) == SPICE_STATUS_OK, "capi parse");
    expect_true(spice_live_create(eng, cir, SPICE_BACKEND_AUTO, SPICE_METHOD_TRAPEZOIDAL, SPICE_STARTUP_OP, &s1) == SPICE_STATUS_OK, "capi s1");
    expect_true(spice_live_step(eng, s1, dt, 25u, &r1) == SPICE_STATUS_OK, "capi s1 step");
    std::string buf(65536, '\0');
    expect_true(spice_live_save_checkpoint_json(s1, buf.data(), buf.size()) == SPICE_STATUS_OK, "capi save ckpt");
    expect_true(spice_live_create(eng, cir, SPICE_BACKEND_AUTO, SPICE_METHOD_TRAPEZOIDAL, SPICE_STARTUP_OP, &s2) == SPICE_STATUS_OK, "capi s2");
    expect_true(spice_live_load_checkpoint_json(eng, s2, buf.c_str()) == SPICE_STATUS_OK, "capi load ckpt");
    expect_true(spice_live_step(eng, s2, dt, 25u, &r2) == SPICE_STATUS_OK, "capi s2 step");
    spice_result_destroy(r1);
    spice_result_destroy(r2);
    spice_live_destroy(s1);
    spice_live_destroy(s2);
    spice_circuit_destroy(cir);
    // Exercise the opaque circuit handle, which must retain both limits after parsing.
    for (bool restricted : {true, false}) {
        const std::string deck = std::string("Diode ramp\nV1 in 0 PWL(0 0 1u 1)\nR1 in out 1k\n"
                                              "D1 out 0 dm\n.model dm D(Is=1e-14)\n.options ") +
                                 (restricted ? "itl1=100 itl4=1" : "itl1=1 itl4=100") + "\n.end\n";
        spice_circuit_t* ramp = nullptr;
        expect_true(spice_circuit_parse_spice(eng, deck.c_str(), nullptr, &ramp) == SPICE_STATUS_OK, "parse ramp");
        const auto expected = restricted ? SPICE_STATUS_NUMERICAL_FAILURE : SPICE_STATUS_OK;
        spice_result_t* result = nullptr;
        expect_true(spice_run_transient(eng, ramp, SPICE_BACKEND_AUTO, 1e-7, 1e-6, SPICE_METHOD_TRAPEZOIDAL,
                                        SPICE_STARTUP_UIC, &result) == expected, "batch ITL4");
        expect_true((result == nullptr) == restricted, "batch publishes only on success");
        if (result) spice_result_destroy(result);
        result = nullptr;
        spice_live_session_t* session = nullptr;
        expect_true(spice_live_create(eng, ramp, SPICE_BACKEND_AUTO, SPICE_METHOD_TRAPEZOIDAL,
                                      SPICE_STARTUP_UIC, &session) == SPICE_STATUS_OK, "live ramp init");
        expect_true(spice_live_step(eng, session, 1e-7, 10u, &result) == expected, "live ITL4");
        expect_true((result == nullptr) == restricted, "live publishes only on success");
        if (result) spice_result_destroy(result);
        spice_live_destroy(session);
        spice_circuit_destroy(ramp);
    }
    spice_engine_destroy(eng);
}

int main() {
    test_live_matches_batch_transient();
    test_live_hot_swap_preserves_capacitor_voltage_and_inductor_current();
    test_power_ledger_and_auto_timestep_and_capi();
    test_live_checkpoint_and_resume_bit_parity();
    if (failures == 0) {
        std::cout << "ALL M2i LIVE ENGINE TESTS PASSED\n";
        return 0;
    }
    std::cerr << failures << " M2i live engine test failure(s)\n";
    return 1;
}
