#pragma once

#include "audit/physical_audit.hpp"
#include "devices/linear_devices.hpp"
#include "linalg/solver.hpp"
#include "solver/newton.hpp"

#include <complex>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace spice::analysis {

struct AnalysisCommonOptions {
    linalg::BackendPreference backend{linalg::BackendPreference::Auto};
    bool enable_audits{true};
    audit::AuditOptions audit_options{};
    solver::NewtonOptions newton_options{};
    double max_backward_error{1.0e-10};
    double temperature_k{300.15}; /* 27 C nominal SI reference */

    // Programmatic callers may still use a common limit. A parsed deck
    // instead defaults each phase independently, even if only ITL1 is set.
    std::optional<std::size_t> transient_iterations;
    void set_deck_limits(std::optional<std::size_t> op, std::optional<std::size_t> step) {
        const auto fallback = solver::NewtonOptions{}.max_iterations;
        newton_options.max_iterations = op.value_or(fallback);
        transient_iterations = step.value_or(fallback);
    }

    [[nodiscard]] solver::NewtonOptions step_newton() const {
        auto options = newton_options;
        options.max_iterations = transient_iterations.value_or(options.max_iterations);
        return options;
    }
};

struct OpResult {
    std::string backend_name;
    std::vector<double> values;
    double backward_error{0.0};
    linalg::SolverStats solver_stats{};
    std::optional<solver::NewtonReport> newton;
    std::optional<audit::AuditReport> audit;
};

struct DcSweepOptions {
    std::string source_id;
    double start{0.0};
    double stop{0.0};
    double step{0.0};
    std::vector<double> explicit_values; /* Non-empty overrides start/stop/step (for .DC DEC/OCT/LIST) */
    std::size_t max_points{100'000};
    AnalysisCommonOptions common{};
};

struct DcSweepPoint {
    double sweep_value{0.0};
    std::vector<double> values;
};

struct DcSweepResult {
    std::string backend_name;
    std::vector<DcSweepPoint> points;
    double worst_backward_error{0.0};
    linalg::SolverStats solver_stats{};
};

struct AcOptions {
    std::vector<double> frequencies_hz;
    AnalysisCommonOptions common{};
};

struct AcPoint {
    double frequency_hz{0.0};
    std::vector<std::complex<double>> values;
};

struct AcResult {
    std::string backend_name;
    std::vector<AcPoint> points;
    std::vector<double> operating_point;
    double worst_backward_error{0.0};
    linalg::SolverStats solver_stats{};
    std::optional<audit::AuditReport> audit;
};

enum class IntegrationMethod {
    BackwardEuler,
    Trapezoidal,
    Bdf2
};

enum class StartupMode {
    OperatingPoint,
    Uic
};

struct TransientOptions {
    solver::TransientProfile* profile{nullptr}; // Optional caller-owned counters.
    double step_s{0.0};
    double stop_s{0.0};
    IntegrationMethod method{IntegrationMethod::Trapezoidal};
    StartupMode startup{StartupMode::OperatingPoint};
    std::size_t max_steps{1'000'000};
    /* Adaptive Local Truncation Error (LTE) step control (ARCH-EQ-004). */
    bool adaptive{false};
    double min_step_s{1.0e-15};
    double max_step_s{0.0}; /* 0 => default to step_s */
    double lte_reltol{1.0e-3};
    double lte_abstol{1.0e-6}; // Node voltage (V)
    double lte_current_abstol{1.0e-9}; // MNA branch current (A)
    AnalysisCommonOptions common{};
    // Limit growth on voltage-controlled B3SOI trap steps (ARCH-QUAL-044).
    bool limit_soi_growth{false};
    // Opt-in assertion that the stateless B3SOI provider ignores $simparam("iteration").
    bool reuse_soi_stamps{false};
    // Assert deterministic, iteration-independent B3SOI stamps at identical local bias.
    bool bypass_soi_devices{false};
    bool predict_soi_devices{false}; // Experimental tangent prediction with exact final evaluation.
    bool soi_contact_lte{false}; // Bound interpolation error in directly driven DD contact currents.
    bool soi_retry_growth{false}; // Limit two proposals after LTE recovery, stopping at a source corner.
    bool soi_pi{false}; // Dampen SOI timestep proposals using accepted error history.
    // Explicit guarantee that the provider also ignores absolute time.
    bool autonomous_soi{false};
    bool soi_local_bypass{false}; // Stationary-device tangent on nonconverging probes only.
    bool soi_certify{false}; // Allow certification before the last device probe.
    bool soi_warm_start{false}; // Use accepted-history prediction only as the Newton seed.
    // Reference-grid comparison only. Retain charge LTE, omit the additional nodal voltage estimator.
    bool soi_charge_lte{false};
    bool soi_step_control{false}; // Independent charge limits, event fitting and order promotion.
    bool soi_body_forecast{false}; // Restrict next-step prediction to directly mapped body voltages.
    bool soi_forecast{false}; // Limit growth using same-sign voltage trends on direct storage.
    bool soi_gear3{false}; // Variable-step Gear3 on smooth SOI history, with order restart.
    bool soi_filter{false}; // Smooth growth only after two accepted trap estimates.
    bool soi_recovery{false}; // Unequal-step SOI trap estimator with bounded reversal cancellation.
};

struct TransientSample {
    double time_s{0.0};
    std::vector<double> values;
};

struct TransientResult {
    std::string backend_name;
    std::vector<TransientSample> samples;
    double worst_backward_error{0.0};
    linalg::SolverStats solver_stats{};
    std::size_t total_newton_iterations{0};
    std::size_t accepted_steps{0};
    std::size_t rejected_steps{0};
    std::size_t osdi_calls{0}; // Newton callbacks, excluding operating point and history publication.
    std::size_t certified_iterates{0}; // Includes attempts subsequently rejected by LTE.
    std::size_t warm_starts{0};
    std::size_t warm_fallbacks{0};
    // Indexed by voltage unknown. Attribute the measured guard before any
    // forecast or contact correction, with first row winning exact ties.
    struct VoltageLimit { std::size_t kept{}, retry{}, close_second{}; };
    std::vector<VoltageLimit> voltage_limits;
    std::size_t voltage_only_retries{0}; // Charge would have accepted this trial.
    std::size_t charge_retries{0}; // Charge alone required a retry.
    std::size_t gear3_steps{0}; // Accepted third-order intervals only.
    std::size_t filtered_steps{0};
    std::size_t recovery_caps{0};
    std::size_t predicted_devices{0};
    std::size_t device_bypasses{0}; // Individual device calls avoided across Newton iterations.
    std::size_t stamp_reuses{0}; // Includes trials subsequently rejected by LTE.
    double min_step_used_s{0.0};
    double max_step_used_s{0.0};
    std::optional<audit::AuditReport> audit;
};

[[nodiscard]] core::Diagnostic run_op(
    devices::CompiledPlan& plan,
    const AnalysisCommonOptions& opts,
    OpResult& out_result);

[[nodiscard]] core::Diagnostic run_dc_sweep(
    devices::CompiledPlan& plan,
    const DcSweepOptions& opts,
    DcSweepResult& out_result);

[[nodiscard]] core::Diagnostic run_ac(
    devices::CompiledPlan& plan,
    const AcOptions& opts,
    AcResult& out_result);

// Synchronous borrowed view of initialization and each accepted state.
// A sink replaces sample retention. Failure ends the run without a result.
struct TransientSink {
    virtual ~TransientSink() = default;
    virtual core::Diagnostic accept(double seconds, std::span<const double> values) = 0;
};

[[nodiscard]] core::Diagnostic run_transient(
    devices::CompiledPlan& plan,
    const TransientOptions& opts,
    TransientResult& out_result,
    TransientSink* sink = nullptr);

}  // namespace spice::analysis
