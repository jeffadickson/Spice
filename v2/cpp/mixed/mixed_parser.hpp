#pragma once

#include "core/circuit.hpp"
#include "core/types.hpp"
#include "mixed/mixed_signal.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace spice::mixed {

/*
 * M4a Mixed-Signal Language Front-Ends (PLAN-V2-009, ARCH-MS-001):
 *   1. XSPICE-style code-model netlist parser & lowerer (`A` elements + `.MODEL`):
 *      d_and, d_nand, d_or, d_nor, d_xor, d_inv/d_inverter, d_buf/d_buffer,
 *      d_dff, d_clock/d_osc, adc_bridge (A2DConnect), dac_bridge (D2AConnect).
 *   2. Verilog-AMS / SystemVerilog-RNM digital & `wreal` module subset parser:
 *      module/endmodule, logic/wire/reg/wreal/real declarations, continuous logic &
 *      wreal `assign` (including ternary mux and affine real expressions), gate
 *      primitives, and `always @(posedge clk)` non-blocking sequential blocks.
 *
 * Both front-ends compile purely into `DigitalEngine` + `A2DConnect`/`D2AConnect`
 * structures before simulation starts, keeping discrete logic completely decoupled
 * from the analog DAE Newton hot loop.
 */

struct ParsedMixedSystem {
    std::string name;
    std::unordered_map<std::string, NetId> nets;
    std::unordered_map<std::string, WrealId> wreals;
    std::vector<A2DConnect> a2d_connects;
    std::vector<D2AConnect> d2a_connects;
};

/*
 * Parse an XSPICE-style code-model block (`.MODEL` + `A` elements) and lower all
 * digital elements into `engine` and mixed-signal bridges into `out_system`.
 *
 * `analog_node_lookup` maps a lowercase analog node name (e.g. "vin", "out") to
 * its `core::NodeId` for `adc_bridge` resolution. Pass an empty map if no `adc_bridge`
 * is used, or populate from `ParsedDeck::node_name_to_id`.
 */
[[nodiscard]] core::Diagnostic parse_xspice_mixed_netlist(
    const std::string& netlist_text,
    const std::unordered_map<std::string, core::NodeId>& analog_node_lookup,
    DigitalEngine& engine,
    ParsedMixedSystem& out_system);

/*
 * Parse a Verilog-AMS / SV-RNM digital & `wreal` module definition and compile it
 * into `engine`, recording all declared `Logic4` and `Wreal` net handles in `out_system`.
 */
[[nodiscard]] core::Diagnostic parse_verilog_rnm_module(
    const std::string& source_text,
    DigitalEngine& engine,
    ParsedMixedSystem& out_system);

}  // namespace spice::mixed
