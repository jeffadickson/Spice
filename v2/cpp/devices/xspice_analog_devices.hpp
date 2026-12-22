#pragma once

#include "core/circuit.hpp"
#include "dae/device.hpp"

#include <complex>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace spice::devices {

/*
 * Native clean-room XSPICE analog code-model device factory (A elements).
 *
 * Covers the native analog & mixed-signal models:
 *   Potentiometer, Pswitch, Climit, Ilimit, Sidiode, Spice2Poly, MultiInputPwl,
 *   Hyst, Pwlts, InductorIc, Int, Memristor, Delay, Tline, Cpline, Xfer, Adc, Dac,
 *   Gain, Summer, Mult, Divide, Limit, Pwl, DDff, DFdiv, DOsc, DJkff, DDlatch,
 *   FileSource, DSource, DState, DRam, DVcd, Table2d, Table3d, DigitalGate (fused
 *   topologically sorted gate bank incl. d_tristate), and DProcess (POSIX pipe peer).
 *
 * All devices satisfy universal DAE contracts with commit/rollback trial state and
 * reset_history() isolation across repeated analyses. Frequency-dependent linear
 * models (Tline, Cpline, Delay, Xfer, InductorIc) override the complex AC matrix
 * through overwrite_xspice_analog_ac_matrix().
 */

[[nodiscard]] std::size_t xspice_analog_branch_count(const core::XspiceAnalogSpec& spec) noexcept;
[[nodiscard]] std::size_t xspice_analog_internal_node_count(const core::XspiceAnalogSpec& spec) noexcept;
[[nodiscard]] bool xspice_analog_has_ac_override(const core::XspiceAnalogSpec& spec) noexcept;

[[nodiscard]] std::unique_ptr<dae::Device> create_xspice_analog_device(
    const core::XspiceAnalogSpec& spec,
    std::span<const std::optional<core::UnknownId>> port_unks,
    std::span<const core::UnknownId> branch_unks,
    std::span<const core::UnknownId> internal_unks,
    std::vector<std::pair<std::uint32_t, std::uint32_t>>& out_coords);

struct DigitalGateBankEntry {
    const core::XspiceAnalogSpec* spec{nullptr};
    std::vector<std::optional<core::UnknownId>> port_unks;
};

[[nodiscard]] std::unique_ptr<dae::Device> create_xspice_digital_gate_bank(
    std::span<const DigitalGateBankEntry> entries,
    std::vector<std::pair<std::uint32_t, std::uint32_t>>& out_coords);

void overwrite_xspice_analog_ac_matrix(
    const dae::Device& dev,
    double omega,
    std::span<std::complex<double>> a_vals,
    std::span<const std::size_t> slot_remap) noexcept;

}  // namespace spice::devices
