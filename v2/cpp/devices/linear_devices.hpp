#pragma once

#include "core/circuit.hpp"
#include "dae/device.hpp"

#include <complex>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace spice::devices {

/*
 * Immutable compiled circuit plan mapping a validated Circuit into:
 * - Unknown ordering: non-ground node voltages v(1..N-1), then branch currents.
 * - Canonical CSC sparsity pattern constructed directly from device stencils.
 * - Pre-bound universal DAE Device instances (zero matrix-slot lookups in hot loop).
 */
struct CompiledPlan {
    core::Circuit circuit;
    core::CscPattern pattern;
    std::vector<core::SignalDescriptor> signals;
    std::unordered_map<std::string, core::UnknownId> branch_unknowns;
    std::vector<std::unique_ptr<dae::Device>> devices;
    std::size_t node_unknown_count{0};
    bool has_nonlinear{false};
    bool has_osdi{false};
    std::vector<std::optional<core::SlotId>> node_diag_slots;
    /* Optional (p, n) node unknowns aligned with branch unknowns [node_unknown_count .. unknown_count). */
    std::vector<std::pair<std::optional<core::UnknownId>, std::optional<core::UnknownId>>> branch_terminals;

    [[nodiscard]] std::uint32_t unknown_count() const noexcept { return pattern.dimension; }

    /* Map non-ground NodeId -> UnknownId (returns nullopt for ground node 0). */
    [[nodiscard]] static std::optional<core::UnknownId> node_unknown(core::NodeId n) noexcept {
        if (n.is_ground()) return std::nullopt;
        return core::UnknownId{n.value - 1u};
    }

    /* Evaluate all pre-bound DAE devices into (f, q, df_dx, dq_dx). */
    [[nodiscard]] core::Diagnostic evaluate_all(
        const dae::EvalContext& ctx,
        dae::StampTarget& target) const;

    /* Populate the AC small-signal RHS b_ac for (G + j*omega*C) * x = b_ac. */
    void fill_ac_rhs(std::span<std::complex<double>> rhs) const noexcept;

    /* Collect sorted unique source breakpoints strictly inside (t_start, t_stop). */
    [[nodiscard]] std::vector<double> collect_breakpoints(double t_start, double t_stop) const;

    /* Override a single DC voltage/current source or resistor value temporarily during a DC sweep. */
    [[nodiscard]] core::Diagnostic set_dc_source_override(
        const std::string& source_id,
        std::optional<double> value);

    /* True when sweeping target_id modifies the Jacobian matrix (e.g. a resistor sweep .DC R1 ...). */
    [[nodiscard]] bool dc_sweep_modifies_jacobian(const std::string& target_id) const noexcept;

    /* Override a single independent voltage/current source value during transient co-simulation (e.g. D2A connect). */
    [[nodiscard]] core::Diagnostic set_transient_source_override(
        const std::string& source_id,
        std::optional<double> value);

    /* Scale all independent sources temporarily during source-stepping continuation. */
    void set_source_scale(double scale) noexcept;

    /* Seed non-ground nodes driven directly by grounded independent voltage sources. */
    void seed_grounded_voltage_sources(
        std::span<double> x,
        double scale,
        bool is_tran = false,
        double time_s = 0.0) const noexcept;

    void commit_all_trials() noexcept;
    void rollback_all_trials() noexcept;
    void reset_transient_history() noexcept;

    /* Stamp frequency-dependent devices (e.g., lossless T-lines) into complex AC/SP matrix. */
    void overwrite_frequency_dependent_ac(
        double omega,
        std::span<std::complex<double>> a_vals,
        std::span<const std::size_t> slot_remap = {}) const noexcept;

    /* Indices into `devices` for independent sources (used by DC sweeps and continuation). */
    std::unordered_map<std::string, std::size_t> source_device_indices;
    /* Indices into `devices` for resistors (used by DC resistance sweeps like .DC R1 ...). */
    std::unordered_map<std::string, std::size_t> resistor_device_indices;
    /* Indices into `devices` for lossless transmission lines. */
    std::vector<std::size_t> tline_device_indices;
    /* Indices into `devices` for frequency-domain LAPLACE/FREQ behavioral sources. */
    std::vector<std::size_t> laplace_device_indices;
    /* Indices into `devices` for frequency-dependent XSPICE analog code models (tline, cpline, xfer, delay, inductoric). */
    std::vector<std::size_t> xspice_ac_device_indices;
};

/* Compile a Circuit into a pre-bound CompiledPlan with validated CSC sparsity. */
[[nodiscard]] core::Diagnostic compile_circuit(
    const core::Circuit& circuit,
    CompiledPlan& out_plan,
    std::uint64_t max_unknowns = 1'000'000,
    bool enable_simd_device_batching = true);

}  // namespace spice::devices
