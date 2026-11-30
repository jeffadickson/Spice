#pragma once

/*
 * C++26 Contracts Facade & P2900 Violation Runtime (spice::core::contracts).
 *
 * Bridges three compilation tiers seamlessly under -Wall -Wextra -Wpedantic -Werror
 * and MSVC /W4 /WX:
 *   1. ISO C++26 P2900 (<contracts>, __cpp_contracts >= 202502L):
 *      emits native pre(...), post(r: ...), and contract_assert(...).
 *   2. GCC 14+ native -fcontracts (<experimental/contract>, __cpp_contracts >= 201906L):
 *      emits compiler-checked [[pre: ...]], [[post r: ...]], and [[assert: ...]],
 *      routed through handle_contract_violation() in contracts.cpp.
 *   3. Portable C++26 P2900 semantic fallback (Clang 20 / MSVC /std:c++latest):
 *      evaluates preconditions, postconditions, and assertions with std::source_location
 *      under identical P2900 semantics (Ignore, Observe, Enforce, QuickEnforce).
 *
 * Design boundary:
 *   Untrusted external / C-ABI / parser inputs are validated and return Diagnostic or
 *   std::expected. Contracts enforce internal solver, SIMD, and post-validation invariants.
 */

#include <cstdint>
#include <source_location>
#include <string_view>

#if defined(__cpp_contracts) && __cpp_contracts >= 202502L && __has_include(<contracts>)
    #include <contracts>
    #define SPICE_CPP26_NATIVE_P2900_CONTRACTS 1
    #define SPICE_CPP26_GCC_NATIVE_CONTRACTS 0
#elif defined(__cpp_contracts) && __cpp_contracts >= 201906L && __has_include(<experimental/contract>)
    #include <experimental/contract>
    #define SPICE_CPP26_NATIVE_P2900_CONTRACTS 0
    #define SPICE_CPP26_GCC_NATIVE_CONTRACTS 1
#else
    #define SPICE_CPP26_NATIVE_P2900_CONTRACTS 0
    #define SPICE_CPP26_GCC_NATIVE_CONTRACTS 0
#endif

namespace spice::core::contracts {

/* C++26 P2900 evaluation semantics. */
enum class ContractSemantic : std::uint8_t {
    Ignore = 0,       /* Do not evaluate or report violations */
    Observe = 1,      /* Evaluate, record/invoke observer, and continue */
    Enforce = 2,      /* Evaluate, record/invoke observer, and abort */
    QuickEnforce = 3  /* Fast-path terminate without formatting diagnostics */
};

enum class ContractKind : std::uint8_t {
    Pre = 0,
    Post = 1,
    Assert = 2
};

struct ContractViolationInfo {
    ContractKind kind{ContractKind::Assert};
    std::string_view predicate;
    std::string_view file;
    std::string_view function;
    std::uint_least32_t line{0};
    std::uint_least32_t column{0};
    bool compiler_native{false};
};

using ViolationHandler = void (*)(const ContractViolationInfo&) noexcept;

#if SPICE_CPP26_NATIVE_P2900_CONTRACTS
inline constexpr std::string_view kContractsBackendName = "cpp26-p2900-native";
inline constexpr bool kCompilerNativeContracts = true;
#elif SPICE_CPP26_GCC_NATIVE_CONTRACTS
inline constexpr std::string_view kContractsBackendName = "gcc-native-fcontracts";
inline constexpr bool kCompilerNativeContracts = true;
#else
inline constexpr std::string_view kContractsBackendName = "cpp26-p2900-portable";
inline constexpr bool kCompilerNativeContracts = false;
#endif

[[nodiscard]] ContractSemantic active_semantic() noexcept;
void set_active_semantic(ContractSemantic sem) noexcept;

[[nodiscard]] ViolationHandler violation_observer() noexcept;
void set_violation_observer(ViolationHandler handler) noexcept;

[[nodiscard]] std::uint64_t violation_count() noexcept;
void reset_violation_count() noexcept;

/* Central violation dispatcher invoked by both compiler-native and portable checks. */
void dispatch_violation(const ContractViolationInfo& info) noexcept;

/* Portable contract evaluation helper used when compiler-native contracts are absent. */
inline void check(
    ContractKind kind,
    bool condition,
    std::string_view predicate,
    std::source_location loc = std::source_location::current()) noexcept {
    if (condition) [[likely]] {
        return;
    }
    const auto sem = active_semantic();
    if (sem == ContractSemantic::Ignore) {
        return;
    }
    dispatch_violation(ContractViolationInfo{
        kind,
        predicate,
        loc.file_name(),
        loc.function_name(),
        loc.line(),
        loc.column(),
        false
    });
}

/* RAII guard to temporarily switch contract semantics (e.g. Observe in negative unit tests). */
class ScopedContractSemantic final {
public:
    explicit ScopedContractSemantic(ContractSemantic sem) noexcept
        : prev_(active_semantic()) {
        set_active_semantic(sem);
    }
    ~ScopedContractSemantic() noexcept {
        set_active_semantic(prev_);
    }
    ScopedContractSemantic(const ScopedContractSemantic&) = delete;
    ScopedContractSemantic& operator=(const ScopedContractSemantic&) = delete;

private:
    ContractSemantic prev_;
};

/* RAII guard to install a temporary contract violation observer callback. */
class ScopedViolationObserver final {
public:
    explicit ScopedViolationObserver(ViolationHandler handler) noexcept
        : prev_(violation_observer()) {
        set_violation_observer(handler);
    }
    ~ScopedViolationObserver() noexcept {
        set_violation_observer(prev_);
    }
    ScopedViolationObserver(const ScopedViolationObserver&) = delete;
    ScopedViolationObserver& operator=(const ScopedViolationObserver&) = delete;

private:
    ViolationHandler prev_;
};

}  // namespace spice::core::contracts

/*
 * Function-interface contract macros (placed on function declarations/definitions):
 *   int f(int x) SPICE_FN_PRE(x > 0) SPICE_FN_POST(r, r >= x);
 * Expands to native C++26 pre/post or GCC [[pre:]]/[[post:]] when supported.
 */
#if SPICE_CPP26_NATIVE_P2900_CONTRACTS
    #define SPICE_FN_PRE(cond) pre(cond)
    #define SPICE_FN_POST(ret, cond) post(ret: cond)
    #define SPICE_CONTRACT_ASSERT(cond) contract_assert(cond)
    #define SPICE_CONTRACT_PRE(cond) contract_assert(cond)
    #define SPICE_CONTRACT_POST(cond) contract_assert(cond)
#elif SPICE_CPP26_GCC_NATIVE_CONTRACTS
    #define SPICE_FN_PRE(cond) [[pre: (cond)]]
    #define SPICE_FN_POST(ret, cond) [[post ret: (cond)]]
    #define SPICE_CONTRACT_ASSERT(cond) [[assert: (cond)]]
    #define SPICE_CONTRACT_PRE(cond) [[assert: (cond)]]
    #define SPICE_CONTRACT_POST(cond) [[assert: (cond)]]
#else
    #define SPICE_FN_PRE(cond)
    #define SPICE_FN_POST(ret, cond)
    #define SPICE_CONTRACT_ASSERT(cond) \
        ::spice::core::contracts::check( \
            ::spice::core::contracts::ContractKind::Assert, static_cast<bool>(cond), #cond)
    #define SPICE_CONTRACT_PRE(cond) \
        ::spice::core::contracts::check( \
            ::spice::core::contracts::ContractKind::Pre, static_cast<bool>(cond), #cond)
    #define SPICE_CONTRACT_POST(cond) \
        ::spice::core::contracts::check( \
            ::spice::core::contracts::ContractKind::Post, static_cast<bool>(cond), #cond)
#endif
