#pragma once

#include "core/types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace spice::devices {

/*
 * Compiled Behavioral Expression VM with Forward-Mode Automatic Differentiation
 * (ARCH-DSL-002, ARCH-CAP-004).
 *
 * Parses SPICE/RSpice/PSpice/ngspice behavioral formulas once at compile time into
 * a compact stack bytecode program. Never invokes an external script interpreter in
 * the Newton/device hot loop.
 *
 * Supported syntax:
 * - Numeric literals with SPICE engineering prefixes & optional trailing units
 *   (f, p, n, u, m, k, meg, g, t; e.g. 2.2kOhm, 10ms, 50uA, 100meg)
 * - Operators: +, -, *, /, ^ and ** (right-associative power), unary +, -, !,
 *   comparisons (<, <=, >, >=, ==, !=), logical (&&, ||), ternary (c ? a : b)
 * - Functions: sin, cos, tan, asin, acos, atan, atan2, sinh, cosh, tanh, exp, log,
 *   ln, log10, sqrt, abs, sgn, u/stp, uramp, pow, pwr, pwrs, hypot, min, max,
 *   limit/clamp, if(c,a,b), floor, ceil, round/int, table(x, x0, y0, ...)
 * - Signals & constants: v(node), v(p, n), i(branch_id), time, pi, e
 */

struct ExprEvalResult {
    double value{0.0};
    /* Partial derivatives aligned 1:1 with CompiledExpr::referenced_unknowns(). */
    std::vector<double> partials;
};

class CompiledExpr {
public:
    enum class Op : std::uint8_t {
        PushConst,
        PushTime,
        PushTemp,
        PushUnknown, /* operand = index into referenced_unknowns_ */
        Neg,
        Not,
        Add,
        Sub,
        Mul,
        Div,
        Pow,
        Pwr,
        Pwrs,
        Lt,
        Le,
        Gt,
        Ge,
        Eq,
        Ne,
        And,
        Or,
        Select,
        Sin,
        Cos,
        Tan,
        Asin,
        Acos,
        Atan,
        Atan2,
        Sinh,
        Cosh,
        Tanh,
        Asinh,
        Acosh,
        Atanh,
        Exp,
        Log,
        Log10,
        Db,
        Sqrt,
        Abs,
        Sgn,
        Step,
        Uramp,
        Floor,
        SpicePulse,
        SpiceSin,
        SpiceExp,
        SpiceSffm,
        Ceil,
        Trunc,
        Nint,
        Round,
        Sqr,
        U2,
        Eq0,
        Ne0,
        Gt0,
        Ge0,
        Lt0,
        Le0,
        Hypot,
        Min,
        Max,
        Limit,
        Table /* operand = index into tables_ */
    };

    struct Instruction {
        Op op{Op::PushConst};
        std::uint32_t operand{0};
        double imm{0.0};
    };

    struct TableData {
        std::vector<std::pair<double, double>> points;
        bool extrapolate{false};
    };

    using ResolveNodeFn = std::function<bool(const std::string& node_name, std::int32_t& out_unknown_or_neg1_for_gnd)>;
    using ResolveBranchFn = std::function<bool(const std::string& branch_name, std::uint32_t& out_unknown)>;

    [[nodiscard]] static core::Diagnostic compile(
        const std::string& source,
        const ResolveNodeFn& resolve_node,
        const ResolveBranchFn& resolve_branch,
        CompiledExpr& out_expr);

    [[nodiscard]] const std::vector<core::UnknownId>& referenced_unknowns() const noexcept {
        return referenced_unknowns_;
    }

    /* Evaluate value and exact analytical partials w.r.t. every referenced unknown. */
    [[nodiscard]] core::Diagnostic evaluate(
        std::span<const double> x,
        double time_s,
        ExprEvalResult& out_result,
        double temperature_k = 300.15) const;

private:
    std::vector<Instruction> code_;
    std::vector<core::UnknownId> referenced_unknowns_;
    std::vector<TableData> tables_;
    bool affine_valid_{false};
    double affine_bias_{0.0};
    std::vector<double> affine_coeffs_; /* aligned 1:1 with referenced_unknowns_ when affine_valid_ */
};

}  // namespace spice::devices
