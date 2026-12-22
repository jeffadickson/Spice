#pragma once

#include "core/circuit.hpp"
#include "core/types.hpp"
#include "dae/device.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace spice::devices {

/*
 * Clean-room Verilog-A / Verilog-AMS behavioral frontend and IEEE 1364 discrete-event
 * runtime for DAE co-simulation.
 *
 * Supports:
 *   - Preprocessor: `//` and block comments, recursive `include` (file_dir and
 *     file_dir/include), `timescale` unit scaling.
 *   - Non-ANSI and ANSI module headers with MSB-to-LSB vector port expansion.
 *   - Declarations: parameter [integer|real|string], integer, real, reg, wire,
 *     electrical, input/output/inout.
 *   - IEEE 1364 expressions with context-determined bit-width sizing for comparisons
 *     and case statements, concatenations, bit/part selects, SPICE scale suffixes,
 *     $abstime, V(port[,ref]), and last_crossing(expr, dir).
 *   - Stratified initial-block scheduler: Active -> Inactive (#0) -> Event-NBA
 *     (<= @(posedge|negedge sig)) -> Timed-NBA (<= #delay), plus continuous assign.
 *   - Analog block statements: V/I contributions (<+), assignments, if/case,
 *     @(initial_step | timer | cross | digital_var), and buffered system tasks
 *     ($display, $stop, $error, $fatal) flushed strictly on commit_trial().
 *   - Transactional commit_trial() / rollback_trial() / reset_history() for Newton
 *     and LTE step rejection safety.
 */

[[nodiscard]] core::Diagnostic discover_vams_modules(
    const std::string& file_path,
    std::vector<std::string>& out_module_names);

[[nodiscard]] std::size_t vams_device_branch_count(const core::VamsInstanceSpec& spec);

void collect_vams_breakpoints(
    const core::VamsInstanceSpec& spec,
    double t_start,
    double t_stop,
    std::vector<double>& out_breakpoints);

[[nodiscard]] core::Diagnostic create_vams_device(
    const core::VamsInstanceSpec& spec,
    std::span<const std::optional<core::UnknownId>> port_unks,
    std::span<const core::UnknownId> branch_unks,
    std::vector<std::pair<std::uint32_t, std::uint32_t>>& out_coords,
    std::unique_ptr<dae::Device>& out_dev,
    const core::Circuit* circuit = nullptr);

}  // namespace spice::devices
