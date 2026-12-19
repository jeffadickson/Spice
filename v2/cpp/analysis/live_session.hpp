#pragma once

#include "analysis/analyses.hpp"
#include "core/circuit.hpp"
#include "core/types.hpp"
#include "devices/linear_devices.hpp"
#include "linalg/solver.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace spice::analysis {

/*
 * Recommendation produced by inspecting source waveforms (PULSE edges/periods,
 * SIN frequencies, PWL transitions, PAT bit periods, EXP taus) and passive RC/LC
 * time constants. Mirrors interactive "Auto max-step" advisors with an explicit
 * rationale string so UI/CLI/MCP users know why a timestep was selected.
 */
struct AutoTimestepRecommendation {
    double step_s{1.0e-6};
    double stop_s{1.0e-3};
    double fastest_feature_s{1.0e-5};
    bool symmetric_oscillator_hint{false};
    std::string reason;
};

/*
 * Instantaneous terminal voltage, branch current, and absorbed power (passive sign
 * convention: P > 0 dissipating/storing, P < 0 supplying) for one circuit element.
 */
struct ComponentPowerSample {
    std::string id;
    std::string kind;
    double voltage_v{0.0};
    double current_a{0.0};
    double power_w{0.0};
};

/*
 * Circuit-wide instantaneous power/energy flow ledger computed from a solved MNA state.
 * In steady-state DC, total_dissipated_w + net_reactive_w == total_sourced_w (Tellegen's theorem).
 */
struct PowerLedger {
    double total_sourced_w{0.0};
    double total_dissipated_w{0.0};
    double net_reactive_w{0.0};
    double balance_error_w{0.0};
    double efficiency_pct{0.0};
    std::vector<ComponentPowerSample> components;
};

struct LiveSessionOptions {
    IntegrationMethod method{IntegrationMethod::Trapezoidal};
    StartupMode startup{StartupMode::OperatingPoint};
    AnalysisCommonOptions common{};
};

struct LiveHotSwapReport {
    std::size_t preserved_nodes{0};
    std::size_t preserved_branches{0};
    std::size_t new_unknown_count{0};
    double resumed_time_s{0.0};
};

struct LiveChunkResult {
    std::string backend_name;
    std::vector<std::string> signal_names;
    std::vector<TransientSample> samples;
    std::size_t total_newton_iterations{0};
    double worst_backward_error{0.0};
    double current_time_s{0.0};
    PowerLedger power_ledger{};
};

/*
 * Inspects a canonical Circuit and recommends a transient timestep, stop window,
 * rationale string, and symmetric-oscillator kick hint.
 */
[[nodiscard]] AutoTimestepRecommendation recommend_auto_timestep(const core::Circuit& circuit);

/*
 * Computes instantaneous per-element voltages, currents, powers, and a balanced
 * circuit PowerLedger for a compiled plan and MNA solution vector x at time_s.
 * If x_prev is provided with dt_s > 0, capacitor currents use (C * dv/dt) so reactive
 * energy flow is tracked accurately during transient / live stepping.
 */
[[nodiscard]] PowerLedger compute_power_ledger(
    const devices::CompiledPlan& plan,
    const std::vector<double>& x,
    double time_s,
    double temperature_k,
    const std::vector<double>* x_prev = nullptr,
    double dt_s = 0.0);

/*
 * State-preserving interactive live transient session.
 *
 * Advances the exact same universal DAE F(x,t) + dQ(x,t)/dt = 0 as run_transient(),
 * chunk-by-chunk, while allowing hot_swap_circuit() edits to preserve surviving
 * node voltages (capacitor states) and branch currents (inductor states) across
 * live parameter and topology edits without resetting simulation time.
 */
class LiveSession {
public:
    LiveSession() = default;
    ~LiveSession() = default;
    LiveSession(const LiveSession&) = delete;
    LiveSession& operator=(const LiveSession&) = delete;
    LiveSession(LiveSession&&) noexcept = default;
    LiveSession& operator=(LiveSession&&) noexcept = default;

    [[nodiscard]] core::Diagnostic initialize(
        const core::Circuit& circuit,
        const LiveSessionOptions& opts = {});

    [[nodiscard]] core::Diagnostic hot_swap_circuit(
        const core::Circuit& new_circuit,
        LiveHotSwapReport& out_report);

    [[nodiscard]] core::Diagnostic step_chunk(
        double dt_s,
        std::size_t step_count,
        LiveChunkResult& out_chunk);

    [[nodiscard]] core::Diagnostic reset();

    [[nodiscard]] core::Diagnostic save_checkpoint_json(std::string& out_json) const;
    [[nodiscard]] core::Diagnostic load_checkpoint_json(std::string_view json);

    [[nodiscard]] bool initialized() const noexcept { return initialized_; }
    [[nodiscard]] bool has_complete_history() const noexcept { return has_complete_history_; }
    [[nodiscard]] const std::vector<TransientSample>& history() const noexcept { return history_; }
    [[nodiscard]] double current_time_s() const noexcept { return t_prev_; }
    [[nodiscard]] std::size_t total_steps() const noexcept { return total_steps_; }
    [[nodiscard]] const devices::CompiledPlan& plan() const noexcept { return plan_; }
    [[nodiscard]] const std::vector<double>& current_state() const noexcept { return x_prev_; }
    [[nodiscard]] std::vector<std::string> signal_names() const;

private:
    [[nodiscard]] core::Diagnostic compile_and_prepare_solver(const core::Circuit& circuit);
    [[nodiscard]] core::Diagnostic evaluate_current_state(
        std::vector<double>& out_f,
        std::vector<double>& out_q);

    LiveSessionOptions opts_{};
    devices::CompiledPlan plan_{};
    std::unique_ptr<linalg::RealLinearSolver> solver_;
    std::vector<double> x_prev_;
    std::vector<double> x_prev2_;
    std::vector<double> f_prev_;
    std::vector<double> q_prev_;
    std::vector<double> q_prev2_;
    std::vector<TransientSample> history_;
    bool has_complete_history_{true};
    double t_prev_{0.0};
    double t_prev2_{0.0};
    double last_dt_{0.0};
    std::size_t steps_since_restart_{0};
    std::size_t total_steps_{0};
    bool initialized_{false};
};

}  // namespace spice::analysis
