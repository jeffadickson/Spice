#pragma once

#include "core/circuit.hpp"
#include "dae/device.hpp"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace spice::devices {

using StencilCoords = std::vector<std::pair<std::uint32_t, std::uint32_t>>;

/* Record CSC stencils and instantiate native semiconductor DAE devices (ARCH-CAP-004). */

void record_mosfet_stencil(
    StencilCoords& coords,
    std::optional<core::UnknownId> d,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> s,
    std::optional<core::UnknownId> b,
    std::optional<core::UnknownId> di = std::nullopt,
    std::optional<core::UnknownId> si = std::nullopt);

[[nodiscard]] std::unique_ptr<dae::Device> create_mosfet_device(
    std::optional<core::UnknownId> d,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> s,
    std::optional<core::UnknownId> b,
    core::MosfetSpec spec,
    std::optional<core::UnknownId> di = std::nullopt,
    std::optional<core::UnknownId> si = std::nullopt);

void record_bjt_stencil(
    StencilCoords& coords,
    std::optional<core::UnknownId> c,
    std::optional<core::UnknownId> b,
    std::optional<core::UnknownId> e,
    std::optional<core::UnknownId> s = std::nullopt,
    std::optional<core::UnknownId> ci = std::nullopt,
    std::optional<core::UnknownId> bi = std::nullopt,
    std::optional<core::UnknownId> ei = std::nullopt);

[[nodiscard]] std::unique_ptr<dae::Device> create_bjt_device(
    std::optional<core::UnknownId> c,
    std::optional<core::UnknownId> b,
    std::optional<core::UnknownId> e,
    core::BjtSpec spec,
    std::optional<core::UnknownId> s = std::nullopt,
    std::optional<core::UnknownId> ci = std::nullopt,
    std::optional<core::UnknownId> bi = std::nullopt,
    std::optional<core::UnknownId> ei = std::nullopt);

void record_jfet_stencil(
    StencilCoords& coords,
    std::optional<core::UnknownId> d,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> s,
    std::optional<core::UnknownId> di = std::nullopt,
    std::optional<core::UnknownId> si = std::nullopt);

[[nodiscard]] std::unique_ptr<dae::Device> create_jfet_device(
    std::optional<core::UnknownId> d,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> s,
    core::JfetSpec spec,
    std::optional<core::UnknownId> di = std::nullopt,
    std::optional<core::UnknownId> si = std::nullopt);

void record_igbt_stencil(
    StencilCoords& coords,
    std::optional<core::UnknownId> c,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> e,
    std::optional<core::UnknownId> q_node = std::nullopt);

[[nodiscard]] std::unique_ptr<dae::Device> create_igbt_device(
    std::optional<core::UnknownId> c,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> e,
    core::IgbtSpec spec,
    std::optional<core::UnknownId> q_node = std::nullopt);

void record_thyristor_stencil(
    StencilCoords& coords,
    std::optional<core::UnknownId> a,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> k,
    std::optional<core::UnknownId> latch_node = std::nullopt);

[[nodiscard]] std::unique_ptr<dae::Device> create_thyristor_device(
    std::optional<core::UnknownId> a,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> k,
    core::ThyristorSpec spec,
    std::optional<core::UnknownId> latch_node = std::nullopt);

void record_vdmos_stencil(
    StencilCoords& coords,
    std::optional<core::UnknownId> d,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> s,
    std::optional<core::UnknownId> di = std::nullopt,
    std::optional<core::UnknownId> gi = std::nullopt,
    std::optional<core::UnknownId> si = std::nullopt);

[[nodiscard]] std::unique_ptr<dae::Device> create_vdmos_device(
    std::optional<core::UnknownId> d,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> s,
    core::VdmosSpec spec,
    std::optional<core::UnknownId> di = std::nullopt,
    std::optional<core::UnknownId> gi = std::nullopt,
    std::optional<core::UnknownId> si = std::nullopt);

void record_mesfet_stencil(
    StencilCoords& coords,
    std::optional<core::UnknownId> d,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> s,
    std::optional<core::UnknownId> di = std::nullopt,
    std::optional<core::UnknownId> si = std::nullopt);

[[nodiscard]] std::unique_ptr<dae::Device> create_mesfet_device(
    std::optional<core::UnknownId> d,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> s,
    core::MesfetSpec spec,
    std::optional<core::UnknownId> di = std::nullopt,
    std::optional<core::UnknownId> si = std::nullopt);

}  // namespace spice::devices
