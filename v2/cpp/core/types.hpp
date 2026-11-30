#pragma once

#include "core/contracts.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <numeric>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace spice::core {

/* Compile-time C++ language target identification. */
#if __cplusplus > 202302L || (defined(_MSVC_LANG) && _MSVC_LANG > 202302L)
inline constexpr std::string_view kCppStandardLabel = "C++26";
inline constexpr bool kIsCpp26Build = true;
#elif __cplusplus >= 202302L || (defined(_MSVC_LANG) && _MSVC_LANG >= 202302L)
inline constexpr std::string_view kCppStandardLabel = "C++23";
inline constexpr bool kIsCpp26Build = false;
#else
inline constexpr std::string_view kCppStandardLabel = "C++20";
inline constexpr bool kIsCpp26Build = false;
#endif

/*
 * C++26 Saturation arithmetic wrapper (std::add_sat when available in <numeric>).
 */
template <typename UInt>
    requires (std::is_unsigned_v<UInt> && !std::is_same_v<UInt, bool>)
[[nodiscard]] constexpr UInt saturating_add(UInt a, UInt b) noexcept {
#if defined(__cpp_lib_saturation_arithmetic) && __cpp_lib_saturation_arithmetic >= 202311L
    return std::add_sat(a, b);
#else
    const UInt max_v = std::numeric_limits<UInt>::max();
    return (a > max_v - b) ? max_v : static_cast<UInt>(a + b);
#endif
}

/*
 * Strongly typed identifiers (ARCH-STATE-003) prevent accidental mixing of
 * node indices, MNA unknown indices, device instances, and sparse CSC slots.
 */
struct NodeId {
    std::uint32_t value{0};
    constexpr bool operator==(const NodeId&) const = default;
    constexpr bool is_ground() const noexcept { return value == 0; }
};

struct UnknownId {
    std::uint32_t value{0};
    constexpr bool operator==(const UnknownId&) const = default;
};

struct DeviceId {
    std::uint32_t value{0};
    constexpr bool operator==(const DeviceId&) const = default;
};

struct SlotId {
    std::size_t value{0};
    constexpr bool operator==(const SlotId&) const = default;
};

enum class StatusCode : std::uint32_t {
    Ok = 0,
    InvalidArgument = 1,
    Unsupported = 2,
    ResourceExhausted = 3,
    NumericalFailure = 4
};

struct Diagnostic {
    StatusCode code{StatusCode::Ok};
    std::string message;
    std::string subject;

    [[nodiscard]] bool ok() const noexcept { return code == StatusCode::Ok; }
    static Diagnostic success() { return {}; }
    static Diagnostic error(StatusCode c, std::string msg, std::string subj = {}) {
        return Diagnostic{c, std::move(msg), std::move(subj)};
    }
};

/* C++23/26 monadic result alias for value-or-Diagnostic operations. */
template <typename T>
using Result = std::expected<T, Diagnostic>;

/*
 * Non-owning row-major 2D matrix view leveraging C++23/26 multidimensional
 * subscript operator[row, col] and C++26 contract bounds enforcement.
 */
template <typename Scalar>
class MatrixView2D final {
public:
    constexpr MatrixView2D(Scalar* data, std::size_t rows, std::size_t cols) noexcept
        : data_(data), rows_(rows), cols_(cols) {
        SPICE_CONTRACT_PRE(rows == 0 || cols == 0 || data != nullptr);
    }

    [[nodiscard]] constexpr std::size_t rows() const noexcept { return rows_; }
    [[nodiscard]] constexpr std::size_t cols() const noexcept { return cols_; }

    [[nodiscard]] constexpr Scalar& operator[](std::size_t r, std::size_t c) const noexcept {
        SPICE_CONTRACT_PRE(r < rows_);
        SPICE_CONTRACT_PRE(c < cols_);
        return data_[r * cols_ + c];
    }

    [[nodiscard]] constexpr std::span<Scalar> row_span(std::size_t r) const noexcept {
        SPICE_CONTRACT_PRE(r < rows_);
        return std::span<Scalar>(data_ + r * cols_, cols_);
    }

    [[nodiscard]] constexpr std::span<Scalar> row_subspan(
        std::size_t r,
        std::size_t col_offset,
        std::size_t count) const noexcept {
        SPICE_CONTRACT_PRE(r < rows_);
        SPICE_CONTRACT_PRE(col_offset <= cols_ && count <= cols_ - col_offset);
        return std::span<Scalar>(data_ + r * cols_ + col_offset, count);
    }

private:
    Scalar* data_{nullptr};
    std::size_t rows_{0};
    std::size_t cols_{0};
};

/*
 * Circuit-independent Compressed Sparse Column (CSC) pattern contract
 * (ARCH-LIN-001, ARCH-LIN-005).
 *
 * Invariants enforced by validate():
 * - dimension > 0 and <= max_dimension (explicit caller budget, no 256 cap).
 * - col_ptr.size() == dimension + 1, col_ptr[0] == 0, non-decreasing.
 * - row_idx.size() == col_ptr.back().
 * - Within every column, row indices are strictly increasing and < dimension
 *   (no out-of-range entries, no unsorted entries, no duplicate slots).
 */
struct CscPattern {
    std::uint32_t dimension{0};
    std::vector<std::size_t> col_ptr;
    std::vector<std::uint32_t> row_idx;

    [[nodiscard]] std::size_t nnz() const noexcept { return row_idx.size(); }

    /* Validate all CSC structural invariants before passing to any solver. */
    [[nodiscard]] Diagnostic validate(std::uint64_t max_dimension = 1'000'000) const;

    /* Locate the unique CSC value slot for (row, col), or return false if absent. */
    [[nodiscard]] bool find_slot(std::uint32_t row, std::uint32_t col, SlotId& out_slot) const noexcept;

    /* Monadic C++26 std::expected wrapper for CSC slot lookup. */
    [[nodiscard]] Result<SlotId> find_slot_expected(std::uint32_t row, std::uint32_t col) const {
        SlotId slot{};
        if (!find_slot(row, col, slot)) {
            return std::unexpected(Diagnostic::error(
                StatusCode::InvalidArgument, "CSC pattern slot not found"));
        }
        return slot;
    }
};

}  // namespace spice::core
