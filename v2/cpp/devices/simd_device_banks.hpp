#pragma once

/*
 * C++26 SOA SIMD-Batched Semiconductor Device Banks (SimdDiodeBank, SimdMosfetL1Bank).
 *
 * Packs eligible diodes and Level-1 MOSFETs into contiguous Structure-of-Arrays (SOA)
 * layouts evaluated across hardware SIMD lanes (runtime AVX2+FMA / std::simd) with:
 *   - Zero virtual dispatch per device in the Newton/Transient hot loop
 *   - Zero heap allocations during evaluate()
 *   - Cached temperature-scaled model parameters at constant temperature
 *   - Physics and analytical Jacobians matching scalar DiodeDevice and MosfetDevice
 */

#include "core/circuit.hpp"
#include "dae/device.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace spice::devices {

struct DiodeBankEntry {
    std::optional<core::UnknownId> p;
    std::optional<core::UnknownId> n;
    core::DiodeSpec spec;
};

struct MosfetL1BankEntry {
    std::optional<core::UnknownId> d;
    std::optional<core::UnknownId> g;
    std::optional<core::UnknownId> s;
    std::optional<core::UnknownId> b;
    core::MosfetSpec spec;
};

[[nodiscard]] bool is_simd_diode_eligible(const core::DiodeSpec& spec) noexcept;
[[nodiscard]] bool is_simd_mosfet_l1_eligible(const core::MosfetSpec& spec) noexcept;

[[nodiscard]] std::unique_ptr<dae::Device> create_simd_diode_bank(std::vector<DiodeBankEntry> entries);
[[nodiscard]] std::unique_ptr<dae::Device> create_simd_mosfet_l1_bank(std::vector<MosfetL1BankEntry> entries);

}  // namespace spice::devices
