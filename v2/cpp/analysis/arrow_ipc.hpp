#pragma once

#include "analysis/analyses.hpp"
#include "core/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace spice::analysis {

/*
 * Standards-Compliant Apache Arrow IPC File Format (.arrow / Feather v2) Writer & Reader
 * (DEV-TOOL-004, ARCH-DATA-001).
 *
 * Produces binary Arrow IPC V5 files ("ARROW1\0\0" ... Schema Message ... 64-byte-aligned
 * Float64 RecordBatch Message ... Footer ... int32 footer_len ... "ARROW1") with zero
 * third-party runtime dependencies, readable by pyarrow / Apache.Arrow / Polars / DuckDB
 * as well as Spice V2's built-in reader.
 */

struct ArrowColumn {
    std::string name;
    std::vector<double> values;
};

struct ArrowTable {
    std::vector<ArrowColumn> columns;

    [[nodiscard]] std::size_t num_rows() const noexcept {
        return columns.empty() ? 0u : columns.front().values.size();
    }
};

/* Encode a columnar Float64 table into an Apache Arrow IPC V5 File byte buffer. */
[[nodiscard]] core::Diagnostic encode_arrow_ipc_file(
    const ArrowTable& table,
    std::vector<std::uint8_t>& out_bytes);

/* Decode and validate an Apache Arrow IPC V5 File byte buffer (fail-closed on corruption). */
[[nodiscard]] core::Diagnostic decode_arrow_ipc_file(
    const std::vector<std::uint8_t>& bytes,
    ArrowTable& out_table);

/* Build an ArrowTable from a TransientResult (columns: time_s + all signal IDs). */
[[nodiscard]] ArrowTable transient_to_arrow_table(
    const devices::CompiledPlan& plan,
    const TransientResult& tran);

/* Build an ArrowTable from an AcResult (columns: freq_hz + <sig>_re, <sig>_im). */
[[nodiscard]] ArrowTable ac_to_arrow_table(
    const devices::CompiledPlan& plan,
    const AcResult& ac);

/* Write / read Arrow IPC files directly on disk. */
[[nodiscard]] core::Diagnostic write_arrow_ipc_file(
    const std::string& path,
    const ArrowTable& table);

[[nodiscard]] core::Diagnostic read_arrow_ipc_file(
    const std::string& path,
    ArrowTable& out_table);

}  // namespace spice::analysis
