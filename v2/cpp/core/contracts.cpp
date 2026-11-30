#include "core/contracts.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace spice::core::contracts {

namespace {

std::atomic<std::uint8_t> g_semantic{static_cast<std::uint8_t>(ContractSemantic::Enforce)};
std::atomic<ViolationHandler> g_observer{nullptr};
std::atomic<std::uint64_t> g_violation_count{0};

constexpr const char* kind_label(ContractKind k) noexcept {
    switch (k) {
        case ContractKind::Pre: return "pre";
        case ContractKind::Post: return "post";
        case ContractKind::Assert: return "assert";
    }
    return "contract";
}

}  // namespace

ContractSemantic active_semantic() noexcept {
    return static_cast<ContractSemantic>(g_semantic.load(std::memory_order_acquire));
}

void set_active_semantic(ContractSemantic sem) noexcept {
    g_semantic.store(static_cast<std::uint8_t>(sem), std::memory_order_release);
}

ViolationHandler violation_observer() noexcept {
    return g_observer.load(std::memory_order_acquire);
}

void set_violation_observer(ViolationHandler handler) noexcept {
    g_observer.store(handler, std::memory_order_release);
}

std::uint64_t violation_count() noexcept {
    return g_violation_count.load(std::memory_order_acquire);
}

void reset_violation_count() noexcept {
    g_violation_count.store(0, std::memory_order_release);
}

void dispatch_violation(const ContractViolationInfo& info) noexcept {
    const auto sem = active_semantic();
    if (sem == ContractSemantic::Ignore) {
        return;
    }
    if (sem == ContractSemantic::QuickEnforce) {
        std::abort();
    }

    g_violation_count.fetch_add(1, std::memory_order_acq_rel);

    if (const auto obs = violation_observer(); obs != nullptr) {
        obs(info);
    }

    if (sem == ContractSemantic::Enforce) {
        std::fprintf(
            stderr,
            "[spice-v2 contract %s violation%s] %.*s at %.*s:%u (%.*s)\n",
            kind_label(info.kind),
            info.compiler_native ? " (compiler-native)" : "",
            static_cast<int>(info.predicate.size()),
            info.predicate.data(),
            static_cast<int>(info.file.size()),
            info.file.data(),
            static_cast<unsigned>(info.line),
            static_cast<int>(info.function.size()),
            info.function.data());
        std::abort();
    }
}

}  // namespace spice::core::contracts

#if SPICE_CPP26_GCC_NATIVE_CONTRACTS
/*
 * Global GCC -fcontracts violation handler hook.
 * Translates compiler-emitted [[pre:]], [[post:]], and [[assert:]] violations
 * directly into spice::core::contracts::dispatch_violation so P2900 Observe/Enforce
 * semantics and test observers work uniformly across GCC, Clang, and MSVC.
 */
void handle_contract_violation(const std::experimental::contract_violation& v) {
    using spice::core::contracts::ContractKind;
    using spice::core::contracts::ContractViolationInfo;

    ContractKind kind = ContractKind::Assert;
    const auto level = v.assertion_level();
    (void)level;
    if (v.comment().starts_with("pre")) {
        kind = ContractKind::Pre;
    }

    spice::core::contracts::dispatch_violation(ContractViolationInfo{
        kind,
        v.comment(),
        v.file_name(),
        v.function_name(),
        static_cast<std::uint_least32_t>(v.line_number()),
        0u,
        true
    });
}
#endif
