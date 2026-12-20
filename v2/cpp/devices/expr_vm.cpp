#include "devices/expr_vm.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <numbers>
#include <string_view>

namespace spice::devices {

namespace {

using core::Diagnostic;
using core::StatusCode;
using core::UnknownId;

constexpr std::size_t kMaxExprDepth = 128u;
constexpr std::size_t kMaxInstructions = 8192u;
constexpr std::size_t kMaxTablePoints = 1024u;

double round_half_to_even(double x) noexcept {
    const double f = std::floor(x);
    const double frac = x - f;
    if (frac < 0.5) return f;
    if (frac > 0.5) return f + 1.0;
    return (std::fmod(f, 2.0) == 0.0) ? f : (f + 1.0);
}

std::string to_lower_ascii(std::string_view sv) {
    std::string out(sv.size(), '\0');
    for (std::size_t i = 0; i < sv.size(); ++i) {
        out[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(sv[i])));
    }
    return out;
}

bool parse_spice_suffix(const std::string& suf, double& out_scale) noexcept {
    if (suf.empty()) {
        out_scale = 1.0;
        return true;
    }
    /* Match multi-char SI prefixes first, then single-char prefix allowing SPICE unit tails (e.g. kOhm, ms, uA, nF, Hz). */
    if (suf.rfind("meg", 0) == 0) {
        out_scale = 1e6;
        return true;
    }
    if (suf.rfind("mil", 0) == 0) {
        out_scale = 25.4e-6;
        return true;
    }
    /* Standalone bare SI unit tokens without multiplier prefix (V, A, s, Hz, Ohm, F, H, W). */
    if (suf == "v" || suf == "a" || suf == "s" || suf == "hz" || suf == "ohm" || suf == "ohms" ||
        suf == "h" || suf == "w" || suf == "sec") {
        out_scale = 1.0;
        return true;
    }
    switch (suf[0]) {
        case 'f':
            if (suf == "f" || suf == "fa" || suf == "fv" || suf == "fs" || suf == "ff" || suf == "fh" || suf == "fhz" || suf == "fohm") {
                out_scale = (suf == "f") ? 1e-15 : 1e-15;
                return true;
            }
            return false;
        case 'p':
            out_scale = 1e-12;
            return true;
        case 'n':
            out_scale = 1e-9;
            return true;
        case 'u':
            out_scale = 1e-6;
            return true;
        case 'm':
            out_scale = 1e-3;
            return true;
        case 'k':
            out_scale = 1e3;
            return true;
        case 'g':
            out_scale = 1e9;
            return true;
        case 't':
            out_scale = 1e12;
            return true;
        default:
            return false;
    }
}

class ExprParser {
public:
    ExprParser(
        std::string_view src,
        const CompiledExpr::ResolveNodeFn& resolve_node,
        const CompiledExpr::ResolveBranchFn& resolve_branch,
        std::vector<CompiledExpr::Instruction>& code,
        std::vector<UnknownId>& refs,
        std::vector<CompiledExpr::TableData>& tables)
        : src_(src),
          resolve_node_(resolve_node),
          resolve_branch_(resolve_branch),
          code_(code),
          refs_(refs),
          tables_(tables) {}

    Diagnostic parse() {
        skip_ws();
        if (eof()) {
            return Diagnostic::error(StatusCode::InvalidArgument, "empty behavioral expression");
        }
        if (auto d = parse_ternary(0); !d.ok()) return d;
        skip_ws();
        if (!eof()) {
            return Diagnostic::error(
                StatusCode::InvalidArgument, "unexpected trailing token in expression");
        }
        return Diagnostic::success();
    }

private:
    bool eof() const noexcept { return pos_ >= src_.size(); }
    char peek(std::size_t offset = 0) const noexcept {
        return (pos_ + offset >= src_.size()) ? '\0' : src_[pos_ + offset];
    }

    void skip_ws() noexcept {
        while (!eof() && std::isspace(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
    }

    Diagnostic emit(CompiledExpr::Instruction ins) {
        if (code_.size() >= kMaxInstructions) {
            return Diagnostic::error(
                StatusCode::ResourceExhausted, "behavioral expression exceeds instruction budget");
        }
        code_.push_back(ins);
        return Diagnostic::success();
    }

    std::uint32_t intern_unknown(UnknownId u) {
        for (std::uint32_t i = 0; i < refs_.size(); ++i) {
            if (refs_[i] == u) return i;
        }
        const auto idx = static_cast<std::uint32_t>(refs_.size());
        refs_.push_back(u);
        return idx;
    }

    Diagnostic parse_ternary(std::size_t depth) {
        if (depth > kMaxExprDepth) {
            return Diagnostic::error(StatusCode::ResourceExhausted, "expression nesting too deep");
        }
        if (auto d = parse_or(depth); !d.ok()) return d;
        skip_ws();
        if (peek() == '?') {
            ++pos_;
            if (auto d = parse_ternary(depth + 1); !d.ok()) return d;
            skip_ws();
            if (peek() != ':') {
                return Diagnostic::error(StatusCode::InvalidArgument, "expected ':' in ternary expression");
            }
            ++pos_;
            if (auto d = parse_ternary(depth + 1); !d.ok()) return d;
            return emit({CompiledExpr::Op::Select, 0, 0.0});
        }
        return Diagnostic::success();
    }

    Diagnostic parse_or(std::size_t depth) {
        if (auto d = parse_and(depth); !d.ok()) return d;
        while (true) {
            skip_ws();
            if (peek() == '|') {
                pos_ += (peek(1) == '|') ? 2u : 1u;
                if (auto d = parse_and(depth); !d.ok()) return d;
                if (auto d = emit({CompiledExpr::Op::Or, 0, 0.0}); !d.ok()) return d;
            } else {
                break;
            }
        }
        return Diagnostic::success();
    }

    Diagnostic parse_and(std::size_t depth) {
        if (auto d = parse_equality(depth); !d.ok()) return d;
        while (true) {
            skip_ws();
            if (peek() == '&') {
                pos_ += (peek(1) == '&') ? 2u : 1u;
                if (auto d = parse_equality(depth); !d.ok()) return d;
                if (auto d = emit({CompiledExpr::Op::And, 0, 0.0}); !d.ok()) return d;
            } else {
                break;
            }
        }
        return Diagnostic::success();
    }

    Diagnostic parse_equality(std::size_t depth) {
        if (auto d = parse_relational(depth); !d.ok()) return d;
        while (true) {
            skip_ws();
            if (peek() == '=' && peek(1) == '=') {
                pos_ += 2u;
                if (auto d = parse_relational(depth); !d.ok()) return d;
                if (auto d = emit({CompiledExpr::Op::Eq, 0, 0.0}); !d.ok()) return d;
            } else if (peek() == '!' && peek(1) == '=') {
                pos_ += 2u;
                if (auto d = parse_relational(depth); !d.ok()) return d;
                if (auto d = emit({CompiledExpr::Op::Ne, 0, 0.0}); !d.ok()) return d;
            } else {
                break;
            }
        }
        return Diagnostic::success();
    }

    Diagnostic parse_relational(std::size_t depth) {
        if (auto d = parse_add_sub(depth); !d.ok()) return d;
        while (true) {
            skip_ws();
            if (peek() == '<' && peek(1) == '=') {
                pos_ += 2u;
                if (auto d = parse_add_sub(depth); !d.ok()) return d;
                if (auto d = emit({CompiledExpr::Op::Le, 0, 0.0}); !d.ok()) return d;
            } else if (peek() == '>' && peek(1) == '=') {
                pos_ += 2u;
                if (auto d = parse_add_sub(depth); !d.ok()) return d;
                if (auto d = emit({CompiledExpr::Op::Ge, 0, 0.0}); !d.ok()) return d;
            } else if (peek() == '<') {
                ++pos_;
                if (auto d = parse_add_sub(depth); !d.ok()) return d;
                if (auto d = emit({CompiledExpr::Op::Lt, 0, 0.0}); !d.ok()) return d;
            } else if (peek() == '>') {
                ++pos_;
                if (auto d = parse_add_sub(depth); !d.ok()) return d;
                if (auto d = emit({CompiledExpr::Op::Gt, 0, 0.0}); !d.ok()) return d;
            } else {
                break;
            }
        }
        return Diagnostic::success();
    }

    Diagnostic parse_add_sub(std::size_t depth) {
        if (auto d = parse_mul_div(depth); !d.ok()) return d;
        while (true) {
            skip_ws();
            const char ch = peek();
            if (ch == '+' || ch == '-') {
                ++pos_;
                if (auto d = parse_mul_div(depth); !d.ok()) return d;
                if (auto d = emit({ch == '+' ? CompiledExpr::Op::Add : CompiledExpr::Op::Sub, 0, 0.0});
                    !d.ok()) {
                    return d;
                }
            } else {
                break;
            }
        }
        return Diagnostic::success();
    }

    Diagnostic parse_mul_div(std::size_t depth) {
        if (auto d = parse_unary(depth); !d.ok()) return d;
        while (true) {
            skip_ws();
            const char ch = peek();
            if ((ch == '*' && peek(1) != '*') || ch == '/') {
                ++pos_;
                if (auto d = parse_unary(depth); !d.ok()) return d;
                if (auto d = emit({ch == '*' ? CompiledExpr::Op::Mul : CompiledExpr::Op::Div, 0, 0.0});
                    !d.ok()) {
                    return d;
                }
            } else {
                break;
            }
        }
        return Diagnostic::success();
    }

    Diagnostic parse_unary(std::size_t depth) {
        if (depth > kMaxExprDepth) {
            return Diagnostic::error(StatusCode::ResourceExhausted, "expression nesting too deep");
        }
        skip_ws();
        if (peek() == '+') {
            ++pos_;
            return parse_unary(depth + 1);
        }
        if (peek() == '-') {
            ++pos_;
            if (auto d = parse_unary(depth + 1); !d.ok()) return d;
            return emit({CompiledExpr::Op::Neg, 0, 0.0});
        }
        if (peek() == '!' && peek(1) != '=') {
            ++pos_;
            if (auto d = parse_unary(depth + 1); !d.ok()) return d;
            return emit({CompiledExpr::Op::Not, 0, 0.0});
        }
        return parse_power(depth);
    }

    Diagnostic parse_power(std::size_t depth) {
        if (auto d = parse_primary(depth); !d.ok()) return d;
        skip_ws();
        if (peek() == '^') {
            ++pos_;
            if (auto d = parse_unary(depth + 1); !d.ok()) return d;
            return emit({CompiledExpr::Op::Pow, 0, 0.0});
        }
        if (peek() == '*' && peek(1) == '*') {
            pos_ += 2u;
            if (auto d = parse_unary(depth + 1); !d.ok()) return d;
            return emit({CompiledExpr::Op::Pow, 0, 0.0});
        }
        return Diagnostic::success();
    }

    std::string parse_ident() {
        skip_ws();
        const std::size_t start = pos_;
        while (!eof()) {
            const unsigned char c = static_cast<unsigned char>(src_[pos_]);
            if (std::isalnum(c) || c == '_' || c == '.' || c == ':' || c == '$') {
                ++pos_;
            } else {
                break;
            }
        }
        return std::string(src_.substr(start, pos_ - start));
    }

    Diagnostic parse_const_number(double& out_val) {
        skip_ws();
        double sign = 1.0;
        if (peek() == '+') {
            ++pos_;
            skip_ws();
        } else if (peek() == '-') {
            sign = -1.0;
            ++pos_;
            skip_ws();
        }
        const char* start_ptr = src_.data() + pos_;
        char* end_ptr = nullptr;
        double val = std::strtod(start_ptr, &end_ptr);
        if (end_ptr == start_ptr || !std::isfinite(val)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "invalid numeric literal");
        }
        pos_ = static_cast<std::size_t>(end_ptr - src_.data());

        const std::size_t suf_start = pos_;
        while (!eof() && std::isalpha(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
        if (pos_ > suf_start) {
            const std::string suf = to_lower_ascii(src_.substr(suf_start, pos_ - suf_start));
            double scale = 1.0;
            if (!parse_spice_suffix(suf, scale)) {
                return Diagnostic::error(StatusCode::InvalidArgument, "unknown engineering suffix: " + suf);
            }
            val *= scale;
        }
        out_val = sign * val;
        return Diagnostic::success();
    }

    Diagnostic parse_const_factor(double& out_val, std::size_t depth) {
        if (depth > kMaxExprDepth) {
            return Diagnostic::error(StatusCode::InvalidArgument, "constant expression nesting too deep");
        }
        skip_ws();
        if (peek() == '+') {
            ++pos_;
            return parse_const_factor(out_val, depth + 1u);
        }
        if (peek() == '-') {
            ++pos_;
            double inner = 0.0;
            if (auto d = parse_const_factor(inner, depth + 1u); !d.ok()) return d;
            out_val = -inner;
            return Diagnostic::success();
        }
        if (peek() == '(') {
            ++pos_;
            if (auto d = parse_const_add(out_val, depth + 1u); !d.ok()) return d;
            skip_ws();
            if (peek() != ')') {
                return Diagnostic::error(StatusCode::InvalidArgument, "missing ')' in constant expression");
            }
            ++pos_;
            return Diagnostic::success();
        }
        return parse_const_number(out_val);
    }

    Diagnostic parse_const_mul(double& out_val, std::size_t depth) {
        if (auto d = parse_const_factor(out_val, depth); !d.ok()) return d;
        while (true) {
            skip_ws();
            const char op = peek();
            if (op != '*' && op != '/') break;
            ++pos_;
            double rhs = 0.0;
            if (auto d = parse_const_factor(rhs, depth + 1u); !d.ok()) return d;
            if (op == '*') {
                out_val *= rhs;
            } else {
                if (rhs == 0.0) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "division by zero in constant expression");
                }
                out_val /= rhs;
            }
        }
        return Diagnostic::success();
    }

    Diagnostic parse_const_add(double& out_val, std::size_t depth) {
        if (auto d = parse_const_mul(out_val, depth); !d.ok()) return d;
        while (true) {
            skip_ws();
            const char op = peek();
            if (op != '+' && op != '-') break;
            ++pos_;
            double rhs = 0.0;
            if (auto d = parse_const_mul(rhs, depth + 1u); !d.ok()) return d;
            out_val = (op == '+') ? (out_val + rhs) : (out_val - rhs);
        }
        return Diagnostic::success();
    }

    Diagnostic parse_const_expr(double& out_val) {
        if (auto d = parse_const_add(out_val, 0u); !d.ok()) return d;
        if (!std::isfinite(out_val)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "non-finite constant expression");
        }
        return Diagnostic::success();
    }

    bool paren_is_pair_at_pos() const {
        if (peek() != '(') return false;
        int depth = 0;
        for (std::size_t i = pos_; i < src_.size(); ++i) {
            const char c = src_[i];
            if (c == '(') ++depth;
            else if (c == ')') {
                --depth;
                if (depth == 0) return false;
            } else if (c == ',' && depth == 1) {
                return true;
            }
        }
        return false;
    }

    Diagnostic parse_primary(std::size_t depth) {
        skip_ws();
        if (eof()) {
            return Diagnostic::error(StatusCode::InvalidArgument, "unexpected end of expression");
        }
        const char ch = peek();
        if (ch == '(') {
            ++pos_;
            if (auto d = parse_ternary(depth + 1); !d.ok()) return d;
            skip_ws();
            if (peek() != ')') {
                return Diagnostic::error(StatusCode::InvalidArgument, "missing closing ')'");
            }
            ++pos_;
            return Diagnostic::success();
        }
        if (std::isdigit(static_cast<unsigned char>(ch)) || ch == '.') {
            double val = 0.0;
            if (auto d = parse_const_number(val); !d.ok()) return d;
            return emit({CompiledExpr::Op::PushConst, 0, val});
        }
        if (std::isalpha(static_cast<unsigned char>(ch)) || ch == '_') {
            return parse_symbol_or_call(depth);
        }
        return Diagnostic::error(StatusCode::InvalidArgument, "unexpected character in expression");
    }

    Diagnostic parse_table_call(std::size_t depth, bool extrapolate) {
        /* TABLE(x_expr, x0, y0, x1, y1, ...) or PWL(x_expr, x0, y0, x1, y1, ...) */
        if (auto d = parse_ternary(depth + 1); !d.ok()) return d;
        std::vector<std::pair<double, double>> pts;
        while (true) {
            skip_ws();
            if (peek() == ')') {
                ++pos_;
                break;
            }
            if (peek() == ',') {
                ++pos_;
                skip_ws();
            }
            if (peek() == ')') {
                ++pos_;
                break;
            }
            bool paired = false;
            if (paren_is_pair_at_pos()) {
                paired = true;
                ++pos_;
            }
            double xk = 0.0;
            if (auto d = parse_const_expr(xk); !d.ok()) return d;
            skip_ws();
            if (peek() == ',') ++pos_;
            double yk = 0.0;
            if (auto d = parse_const_expr(yk); !d.ok()) return d;
            skip_ws();
            if (paired) {
                if (peek() != ')') {
                    return Diagnostic::error(StatusCode::InvalidArgument, "missing ')' in TABLE pair");
                }
                ++pos_;
            }
            if (pts.size() >= kMaxTablePoints) {
                return Diagnostic::error(StatusCode::ResourceExhausted, "TABLE exceeds maximum point budget");
            }
            pts.emplace_back(xk, yk);
        }
        if (pts.empty()) {
            return Diagnostic::error(StatusCode::InvalidArgument, "TABLE/PWL requires at least one (x, y) point");
        }
        for (std::size_t i = 1; i < pts.size(); ++i) {
            if (pts[i].first < pts[i - 1].first) {
                return Diagnostic::error(StatusCode::InvalidArgument, "TABLE/PWL x-coordinates must be non-decreasing");
            }
        }
        const auto tidx = static_cast<std::uint32_t>(tables_.size());
        tables_.push_back(CompiledExpr::TableData{std::move(pts), extrapolate});
        return emit({CompiledExpr::Op::Table, tidx, 0.0});
    }

    Diagnostic parse_symbol_or_call(std::size_t depth) {
        const std::string raw = parse_ident();
        const std::string lower = to_lower_ascii(raw);
        skip_ws();

        if (peek() != '(') {
            if (lower == "time") {
                return emit({CompiledExpr::Op::PushTime, 0, 0.0});
            }
            if (lower == "temp" || lower == "temper") {
                return emit({CompiledExpr::Op::PushTemp, 0, 0.0});
            }
            if (lower == "pi") {
                return emit({CompiledExpr::Op::PushConst, 0, std::numbers::pi});
            }
            if (lower == "e") {
                return emit({CompiledExpr::Op::PushConst, 0, std::numbers::e});
            }
            return Diagnostic::error(StatusCode::InvalidArgument, "unknown symbol: " + raw);
        }

        /* Function or signal reference: name(...) */
        ++pos_; /* consume '(' */

        if (lower == "v") {
            const std::string n1 = parse_ident();
            skip_ws();
            std::int32_t u1 = -1;
            if (n1.empty() || !resolve_node_(n1, u1)) {
                return Diagnostic::error(StatusCode::InvalidArgument, "unknown node in v(): " + n1);
            }
            if (u1 < 0) {
                if (auto d = emit({CompiledExpr::Op::PushConst, 0, 0.0}); !d.ok()) return d;
            } else {
                const auto slot = intern_unknown(UnknownId{static_cast<std::uint32_t>(u1)});
                if (auto d = emit({CompiledExpr::Op::PushUnknown, slot, 0.0}); !d.ok()) return d;
            }
            if (peek() == ',') {
                ++pos_;
                const std::string n2 = parse_ident();
                skip_ws();
                std::int32_t u2 = -1;
                if (n2.empty() || !resolve_node_(n2, u2)) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "unknown second node in v(): " + n2);
                }
                if (u2 < 0) {
                    if (auto d = emit({CompiledExpr::Op::PushConst, 0, 0.0}); !d.ok()) return d;
                } else {
                    const auto slot = intern_unknown(UnknownId{static_cast<std::uint32_t>(u2)});
                    if (auto d = emit({CompiledExpr::Op::PushUnknown, slot, 0.0}); !d.ok()) return d;
                }
                if (auto d = emit({CompiledExpr::Op::Sub, 0, 0.0}); !d.ok()) return d;
            }
            if (peek() != ')') {
                return Diagnostic::error(StatusCode::InvalidArgument, "missing ')' in v()");
            }
            ++pos_;
            return Diagnostic::success();
        }

        if (lower == "i") {
            const std::string br_name = parse_ident();
            skip_ws();
            if (peek() != ')') {
                return Diagnostic::error(StatusCode::InvalidArgument, "missing ')' in i()");
            }
            ++pos_;
            std::uint32_t u = 0;
            if (br_name.empty() || !resolve_branch_(br_name, u)) {
                return Diagnostic::error(StatusCode::InvalidArgument, "unknown branch in i(): " + br_name);
            }
            const auto slot = intern_unknown(UnknownId{u});
            return emit({CompiledExpr::Op::PushUnknown, slot, 0.0});
        }

        if (lower == "table") {
            return parse_table_call(depth, false);
        }
        if (lower == "pwl") {
            return parse_table_call(depth, true);
        }

        /* Unary math functions */
        auto parse_unary_fn = [&](CompiledExpr::Op op) -> Diagnostic {
            if (auto d = parse_ternary(depth + 1); !d.ok()) return d;
            skip_ws();
            if (peek() != ')') {
                return Diagnostic::error(StatusCode::InvalidArgument, "missing ')' in function call");
            }
            ++pos_;
            return emit({op, 0, 0.0});
        };
        /* Binary math functions */
        auto parse_binary_fn = [&](CompiledExpr::Op op) -> Diagnostic {
            if (auto d = parse_ternary(depth + 1); !d.ok()) return d;
            skip_ws();
            if (peek() != ',') {
                return Diagnostic::error(StatusCode::InvalidArgument, "expected ',' in binary function");
            }
            ++pos_;
            if (auto d = parse_ternary(depth + 1); !d.ok()) return d;
            skip_ws();
            if (peek() != ')') {
                return Diagnostic::error(StatusCode::InvalidArgument, "missing ')' in binary function");
            }
            ++pos_;
            return emit({op, 0, 0.0});
        };
        /* Ternary functions: if(c, a, b), ternary_fcn(c, a, b), limit(x, lo, hi) */
        auto parse_ternary_fn = [&](CompiledExpr::Op op) -> Diagnostic {
            if (auto d = parse_ternary(depth + 1); !d.ok()) return d;
            skip_ws();
            if (peek() != ',') {
                return Diagnostic::error(StatusCode::InvalidArgument, "expected first ',' in ternary function");
            }
            ++pos_;
            if (auto d = parse_ternary(depth + 1); !d.ok()) return d;
            skip_ws();
            if (peek() != ',') {
                return Diagnostic::error(StatusCode::InvalidArgument, "expected second ',' in ternary function");
            }
            ++pos_;
            if (auto d = parse_ternary(depth + 1); !d.ok()) return d;
            skip_ws();
            if (peek() != ')') {
                return Diagnostic::error(StatusCode::InvalidArgument, "missing ')' in ternary function");
            }
            ++pos_;
            return emit({op, 0, 0.0});
        };

        if (lower == "sin") return parse_unary_fn(CompiledExpr::Op::Sin);
        if (lower == "cos") return parse_unary_fn(CompiledExpr::Op::Cos);
        if (lower == "tan") return parse_unary_fn(CompiledExpr::Op::Tan);
        if (lower == "asin") return parse_unary_fn(CompiledExpr::Op::Asin);
        if (lower == "acos") return parse_unary_fn(CompiledExpr::Op::Acos);
        if (lower == "atan" || lower == "arctan") return parse_unary_fn(CompiledExpr::Op::Atan);
        if (lower == "sinh") return parse_unary_fn(CompiledExpr::Op::Sinh);
        if (lower == "cosh") return parse_unary_fn(CompiledExpr::Op::Cosh);
        if (lower == "tanh") return parse_unary_fn(CompiledExpr::Op::Tanh);
        if (lower == "asinh") return parse_unary_fn(CompiledExpr::Op::Asinh);
        if (lower == "acosh") return parse_unary_fn(CompiledExpr::Op::Acosh);
        if (lower == "atanh") return parse_unary_fn(CompiledExpr::Op::Atanh);
        if (lower == "exp") return parse_unary_fn(CompiledExpr::Op::Exp);
        if (lower == "log" || lower == "ln") return parse_unary_fn(CompiledExpr::Op::Log);
        if (lower == "log10") return parse_unary_fn(CompiledExpr::Op::Log10);
        if (lower == "db") return parse_unary_fn(CompiledExpr::Op::Db);
        if (lower == "sqrt") return parse_unary_fn(CompiledExpr::Op::Sqrt);
        if (lower == "sqr") return parse_unary_fn(CompiledExpr::Op::Sqr);
        if (lower == "abs") return parse_unary_fn(CompiledExpr::Op::Abs);
        if (lower == "sgn") return parse_unary_fn(CompiledExpr::Op::Sgn);
        if (lower == "u" || lower == "stp" || lower == "step") return parse_unary_fn(CompiledExpr::Op::Step);
        if (lower == "u2") return parse_unary_fn(CompiledExpr::Op::U2);
        if (lower == "uramp") return parse_unary_fn(CompiledExpr::Op::Uramp);
        if (lower == "eq0") return parse_unary_fn(CompiledExpr::Op::Eq0);
        if (lower == "ne0") return parse_unary_fn(CompiledExpr::Op::Ne0);
        if (lower == "gt0") return parse_unary_fn(CompiledExpr::Op::Gt0);
        if (lower == "ge0") return parse_unary_fn(CompiledExpr::Op::Ge0);
        if (lower == "lt0") return parse_unary_fn(CompiledExpr::Op::Lt0);
        if (lower == "le0") return parse_unary_fn(CompiledExpr::Op::Le0);
        if (lower == "floor") return parse_unary_fn(CompiledExpr::Op::Floor);
        if (lower == "ceil") return parse_unary_fn(CompiledExpr::Op::Ceil);
        if (lower == "int") return parse_unary_fn(CompiledExpr::Op::Trunc);
        if (lower == "nint") return parse_unary_fn(CompiledExpr::Op::Nint);
        if (lower == "round") return parse_unary_fn(CompiledExpr::Op::Round);
        if (lower == "pow") return parse_binary_fn(CompiledExpr::Op::Pow);
        if (lower == "pwr") return parse_binary_fn(CompiledExpr::Op::Pwr);
        if (lower == "pwrs") return parse_binary_fn(CompiledExpr::Op::Pwrs);
        if (lower == "atan2") return parse_binary_fn(CompiledExpr::Op::Atan2);
        if (lower == "hypot") return parse_binary_fn(CompiledExpr::Op::Hypot);
        if (lower == "min") return parse_binary_fn(CompiledExpr::Op::Min);
        if (lower == "max") return parse_binary_fn(CompiledExpr::Op::Max);
        if (lower == "if" || lower == "ternary_fcn") return parse_ternary_fn(CompiledExpr::Op::Select);
        if (lower == "limit" || lower == "clamp") return parse_ternary_fn(CompiledExpr::Op::Limit);

        return Diagnostic::error(StatusCode::InvalidArgument, "unsupported function: " + raw);
    }

    std::string_view src_;
    std::size_t pos_{0};
    const CompiledExpr::ResolveNodeFn& resolve_node_;
    const CompiledExpr::ResolveBranchFn& resolve_branch_;
    std::vector<CompiledExpr::Instruction>& code_;
    std::vector<UnknownId>& refs_;
    std::vector<CompiledExpr::TableData>& tables_;
};

}  // namespace

Diagnostic CompiledExpr::compile(
    const std::string& source,
    const ResolveNodeFn& resolve_node,
    const ResolveBranchFn& resolve_branch,
    CompiledExpr& out_expr) {
    CompiledExpr expr;
    ExprParser parser(
        source, resolve_node, resolve_branch, expr.code_, expr.referenced_unknowns_, expr.tables_);
    if (auto d = parser.parse(); !d.ok()) return d;
    out_expr = std::move(expr);
    return Diagnostic::success();
}

Diagnostic CompiledExpr::evaluate(
    std::span<const double> x,
    double time_s,
    ExprEvalResult& out_result,
    double temperature_k) const {
    const std::size_t n_refs = referenced_unknowns_.size();

    /* Vector-mode forward autodiff: each stack entry carries (val, d/dx_ref[0..n_refs-1]). */
    struct Jet {
        double val{0.0};
        std::vector<double> d;
    };

    std::vector<Jet> stack;
    stack.reserve(24);

    auto make_const = [&](double v) -> Jet { return Jet{v, std::vector<double>(n_refs, 0.0)}; };

    for (const auto& ins : code_) {
        switch (ins.op) {
            case Op::PushConst:
                stack.push_back(make_const(ins.imm));
                break;
            case Op::PushTime:
                stack.push_back(make_const(time_s));
                break;
            case Op::PushTemp:
                stack.push_back(make_const(temperature_k - 273.15));
                break;
            case Op::PushUnknown: {
                const UnknownId u = referenced_unknowns_[ins.operand];
                if (u.value >= x.size() || !std::isfinite(x[u.value])) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "invalid unknown in expression");
                }
                Jet j = make_const(x[u.value]);
                j.d[ins.operand] = 1.0;
                stack.push_back(std::move(j));
                break;
            }
            case Op::Neg: {
                auto& a = stack.back();
                a.val = -a.val;
                for (double& dk : a.d) dk = -dk;
                break;
            }
            case Op::Not: {
                auto& a = stack.back();
                a.val = (a.val == 0.0) ? 1.0 : 0.0;
                std::fill(a.d.begin(), a.d.end(), 0.0);
                break;
            }
            case Op::Add: {
                Jet b = std::move(stack.back());
                stack.pop_back();
                auto& a = stack.back();
                a.val += b.val;
                for (std::size_t k = 0; k < n_refs; ++k) a.d[k] += b.d[k];
                break;
            }
            case Op::Sub: {
                Jet b = std::move(stack.back());
                stack.pop_back();
                auto& a = stack.back();
                a.val -= b.val;
                for (std::size_t k = 0; k < n_refs; ++k) a.d[k] -= b.d[k];
                break;
            }
            case Op::Mul: {
                Jet b = std::move(stack.back());
                stack.pop_back();
                auto& a = stack.back();
                const double av = a.val, bv = b.val;
                a.val = av * bv;
                for (std::size_t k = 0; k < n_refs; ++k) a.d[k] = a.d[k] * bv + av * b.d[k];
                break;
            }
            case Op::Div: {
                Jet b = std::move(stack.back());
                stack.pop_back();
                auto& a = stack.back();
                if (b.val == 0.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "division by zero in expression");
                }
                const double av = a.val, bv = b.val;
                a.val = av / bv;
                const double inv_b2 = 1.0 / (bv * bv);
                for (std::size_t k = 0; k < n_refs; ++k) {
                    a.d[k] = (a.d[k] * bv - av * b.d[k]) * inv_b2;
                }
                break;
            }
            case Op::Pow: {
                Jet b = std::move(stack.back());
                stack.pop_back();
                auto& a = stack.back();
                const double av = a.val, bv = b.val;
                const double pv = std::pow(av, bv);
                if (!std::isfinite(pv)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite pow() in expression");
                }
                a.val = pv;
                const bool b_has_deriv = std::any_of(
                    b.d.begin(), b.d.end(), [](double v) { return v != 0.0; });
                const double d_da = (bv == 0.0) ? 0.0 : bv * std::pow(av, bv - 1.0);
                const double d_db = b_has_deriv ? (pv * std::log(av)) : 0.0;
                if (!std::isfinite(d_da) || (b_has_deriv && !std::isfinite(d_db))) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite pow() derivative");
                }
                for (std::size_t k = 0; k < n_refs; ++k) {
                    a.d[k] = d_da * a.d[k] + (b_has_deriv ? d_db * b.d[k] : 0.0);
                }
                break;
            }
            case Op::Pwr: {
                Jet b = std::move(stack.back());
                stack.pop_back();
                auto& a = stack.back();
                const double abs_a = std::abs(a.val);
                const double sgn_a = (a.val > 0.0) ? 1.0 : ((a.val < 0.0) ? -1.0 : 0.0);
                const double bv = b.val;
                const double pv = std::pow(abs_a, bv);
                if (!std::isfinite(pv)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite pwr() in expression");
                }
                a.val = pv;
                const bool b_has_deriv = std::any_of(
                    b.d.begin(), b.d.end(), [](double v) { return v != 0.0; });
                const double d_da = (bv == 0.0 || abs_a == 0.0) ? 0.0 : sgn_a * bv * std::pow(abs_a, bv - 1.0);
                const double d_db = (b_has_deriv && abs_a > 0.0) ? (pv * std::log(abs_a)) : 0.0;
                for (std::size_t k = 0; k < n_refs; ++k) {
                    a.d[k] = d_da * a.d[k] + (b_has_deriv ? d_db * b.d[k] : 0.0);
                }
                break;
            }
            case Op::Pwrs: {
                Jet b = std::move(stack.back());
                stack.pop_back();
                auto& a = stack.back();
                const double abs_a = std::abs(a.val);
                const double sgn_a = (a.val > 0.0) ? 1.0 : ((a.val < 0.0) ? -1.0 : 0.0);
                const double bv = b.val;
                const double mag = std::pow(abs_a, bv);
                const double pv = sgn_a * mag;
                if (!std::isfinite(pv)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite pwrs() in expression");
                }
                a.val = pv;
                const bool b_has_deriv = std::any_of(
                    b.d.begin(), b.d.end(), [](double v) { return v != 0.0; });
                const double d_da = (bv == 0.0 || abs_a == 0.0) ? 0.0 : bv * std::pow(abs_a, bv - 1.0);
                const double d_db = (b_has_deriv && abs_a > 0.0) ? (pv * std::log(abs_a)) : 0.0;
                for (std::size_t k = 0; k < n_refs; ++k) {
                    a.d[k] = d_da * a.d[k] + (b_has_deriv ? d_db * b.d[k] : 0.0);
                }
                break;
            }
            case Op::Lt:
            case Op::Le:
            case Op::Gt:
            case Op::Ge:
            case Op::Eq:
            case Op::Ne:
            case Op::And:
            case Op::Or: {
                Jet b = std::move(stack.back());
                stack.pop_back();
                auto& a = stack.back();
                bool res = false;
                switch (ins.op) {
                    case Op::Lt: res = a.val < b.val; break;
                    case Op::Le: res = a.val <= b.val; break;
                    case Op::Gt: res = a.val > b.val; break;
                    case Op::Ge: res = a.val >= b.val; break;
                    case Op::Eq: res = a.val == b.val; break;
                    case Op::Ne: res = a.val != b.val; break;
                    case Op::And: res = (a.val != 0.0) && (b.val != 0.0); break;
                    case Op::Or: res = (a.val != 0.0) || (b.val != 0.0); break;
                    default: break;
                }
                a.val = res ? 1.0 : 0.0;
                std::fill(a.d.begin(), a.d.end(), 0.0);
                break;
            }
            case Op::Select: {
                Jet fval = std::move(stack.back());
                stack.pop_back();
                Jet tval = std::move(stack.back());
                stack.pop_back();
                auto& cond = stack.back();
                cond = (cond.val != 0.0) ? std::move(tval) : std::move(fval);
                break;
            }
            case Op::Sin: {
                auto& a = stack.back();
                const double c = std::cos(a.val);
                a.val = std::sin(a.val);
                for (double& dk : a.d) dk *= c;
                break;
            }
            case Op::Cos: {
                auto& a = stack.back();
                const double s = -std::sin(a.val);
                a.val = std::cos(a.val);
                for (double& dk : a.d) dk *= s;
                break;
            }
            case Op::Tan: {
                auto& a = stack.back();
                const double c = std::cos(a.val);
                const double sec2 = 1.0 / (c * c);
                a.val = std::tan(a.val);
                if (!std::isfinite(a.val) || !std::isfinite(sec2)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "tan() singularity");
                }
                for (double& dk : a.d) dk *= sec2;
                break;
            }
            case Op::Asin: {
                auto& a = stack.back();
                if (a.val < -1.0 || a.val > 1.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "asin() domain error");
                }
                const double denom = std::sqrt(std::max(1e-30, 1.0 - a.val * a.val));
                a.val = std::asin(a.val);
                for (double& dk : a.d) dk /= denom;
                break;
            }
            case Op::Acos: {
                auto& a = stack.back();
                if (a.val < -1.0 || a.val > 1.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "acos() domain error");
                }
                const double denom = std::sqrt(std::max(1e-30, 1.0 - a.val * a.val));
                a.val = std::acos(a.val);
                for (double& dk : a.d) dk = -dk / denom;
                break;
            }
            case Op::Atan: {
                auto& a = stack.back();
                const double slope = 1.0 / (1.0 + a.val * a.val);
                a.val = std::atan(a.val);
                for (double& dk : a.d) dk *= slope;
                break;
            }
            case Op::Atan2: {
                Jet xv = std::move(stack.back());
                stack.pop_back();
                auto& yv = stack.back();
                const double r2 = yv.val * yv.val + xv.val * xv.val;
                if (r2 == 0.0) {
                    yv.val = 0.0;
                    std::fill(yv.d.begin(), yv.d.end(), 0.0);
                } else {
                    const double y0 = yv.val, x0 = xv.val;
                    yv.val = std::atan2(y0, x0);
                    for (std::size_t k = 0; k < n_refs; ++k) {
                        yv.d[k] = (x0 * yv.d[k] - y0 * xv.d[k]) / r2;
                    }
                }
                break;
            }
            case Op::Sinh: {
                auto& a = stack.back();
                const double ch = std::cosh(a.val);
                a.val = std::sinh(a.val);
                for (double& dk : a.d) dk *= ch;
                break;
            }
            case Op::Cosh: {
                auto& a = stack.back();
                const double sh = std::sinh(a.val);
                a.val = std::cosh(a.val);
                for (double& dk : a.d) dk *= sh;
                break;
            }
            case Op::Tanh: {
                auto& a = stack.back();
                const double th = std::tanh(a.val);
                const double sech2 = 1.0 - th * th;
                a.val = th;
                for (double& dk : a.d) dk *= sech2;
                break;
            }
            case Op::Asinh: {
                auto& a = stack.back();
                const double inv = 1.0 / std::hypot(1.0, a.val);
                a.val = std::asinh(a.val);
                for (double& dk : a.d) dk *= inv;
                break;
            }
            case Op::Acosh: {
                auto& a = stack.back();
                if (a.val < 1.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "acosh() domain error (x < 1)");
                }
                const double denom = std::sqrt(std::max(1.0e-30, a.val * a.val - 1.0));
                const double inv = 1.0 / denom;
                a.val = std::acosh(a.val);
                for (double& dk : a.d) dk *= inv;
                break;
            }
            case Op::Atanh: {
                auto& a = stack.back();
                if (std::abs(a.val) >= 1.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "atanh() domain error (|x| >= 1)");
                }
                const double inv = 1.0 / std::max(1.0e-30, 1.0 - a.val * a.val);
                a.val = std::atanh(a.val);
                for (double& dk : a.d) dk *= inv;
                break;
            }
            case Op::Exp: {
                auto& a = stack.back();
                if (a.val > 700.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "exp() overflow in expression");
                }
                const double ev = std::exp(a.val);
                a.val = ev;
                for (double& dk : a.d) dk *= ev;
                break;
            }
            case Op::Log: {
                auto& a = stack.back();
                if (a.val <= 0.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "log() domain error (x <= 0)");
                }
                const double inv = 1.0 / a.val;
                a.val = std::log(a.val);
                for (double& dk : a.d) dk *= inv;
                break;
            }
            case Op::Log10: {
                auto& a = stack.back();
                if (a.val <= 0.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "log10() domain error (x <= 0)");
                }
                const double inv = 1.0 / (a.val * std::numbers::ln10);
                a.val = std::log10(a.val);
                for (double& dk : a.d) dk *= inv;
                break;
            }
            case Op::Db: {
                auto& a = stack.back();
                const double mag = std::max(1.0e-30, std::abs(a.val));
                const double sgn = (a.val < 0.0) ? -1.0 : ((a.val > 0.0) ? 1.0 : 0.0);
                const double slope = (20.0 / (mag * std::numbers::ln10)) * sgn;
                a.val = 20.0 * std::log10(mag);
                for (double& dk : a.d) dk *= slope;
                break;
            }
            case Op::Sqrt: {
                auto& a = stack.back();
                if (a.val < 0.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "sqrt() domain error (x < 0)");
                }
                const double sv = std::sqrt(a.val);
                const double slope = (sv > 0.0) ? (0.5 / sv) : 0.0;
                a.val = sv;
                for (double& dk : a.d) dk *= slope;
                break;
            }
            case Op::Abs: {
                auto& a = stack.back();
                const double sgn = (a.val > 0.0) ? 1.0 : ((a.val < 0.0) ? -1.0 : 0.0);
                a.val = std::abs(a.val);
                for (double& dk : a.d) dk *= sgn;
                break;
            }
            case Op::Sgn: {
                auto& a = stack.back();
                a.val = (a.val > 0.0) ? 1.0 : ((a.val < 0.0) ? -1.0 : 0.0);
                std::fill(a.d.begin(), a.d.end(), 0.0);
                break;
            }
            case Op::Step: {
                auto& a = stack.back();
                a.val = (a.val > 0.0) ? 1.0 : ((a.val < 0.0) ? 0.0 : 0.5);
                std::fill(a.d.begin(), a.d.end(), 0.0);
                break;
            }
            case Op::Uramp: {
                auto& a = stack.back();
                if (a.val <= 0.0) {
                    a.val = 0.0;
                    std::fill(a.d.begin(), a.d.end(), 0.0);
                }
                break;
            }
            case Op::Sqr: {
                auto& a = stack.back();
                const double slope = 2.0 * a.val;
                a.val *= a.val;
                for (double& dk : a.d) dk *= slope;
                break;
            }
            case Op::U2: {
                auto& a = stack.back();
                if (a.val <= 0.0) {
                    a.val = 0.0;
                    std::fill(a.d.begin(), a.d.end(), 0.0);
                } else if (a.val >= 1.0) {
                    a.val = 1.0;
                    std::fill(a.d.begin(), a.d.end(), 0.0);
                }
                break;
            }
            case Op::Eq0: {
                auto& a = stack.back();
                a.val = (a.val == 0.0) ? 1.0 : 0.0;
                std::fill(a.d.begin(), a.d.end(), 0.0);
                break;
            }
            case Op::Ne0: {
                auto& a = stack.back();
                a.val = (a.val != 0.0) ? 1.0 : 0.0;
                std::fill(a.d.begin(), a.d.end(), 0.0);
                break;
            }
            case Op::Gt0: {
                auto& a = stack.back();
                a.val = (a.val > 0.0) ? 1.0 : 0.0;
                std::fill(a.d.begin(), a.d.end(), 0.0);
                break;
            }
            case Op::Ge0: {
                auto& a = stack.back();
                a.val = (a.val >= 0.0) ? 1.0 : 0.0;
                std::fill(a.d.begin(), a.d.end(), 0.0);
                break;
            }
            case Op::Lt0: {
                auto& a = stack.back();
                a.val = (a.val < 0.0) ? 1.0 : 0.0;
                std::fill(a.d.begin(), a.d.end(), 0.0);
                break;
            }
            case Op::Le0: {
                auto& a = stack.back();
                a.val = (a.val <= 0.0) ? 1.0 : 0.0;
                std::fill(a.d.begin(), a.d.end(), 0.0);
                break;
            }
            case Op::Floor: {
                auto& a = stack.back();
                a.val = std::floor(a.val);
                std::fill(a.d.begin(), a.d.end(), 0.0);
                break;
            }
            case Op::Ceil: {
                auto& a = stack.back();
                a.val = std::ceil(a.val);
                std::fill(a.d.begin(), a.d.end(), 0.0);
                break;
            }
            case Op::Trunc: {
                auto& a = stack.back();
                a.val = std::trunc(a.val);
                std::fill(a.d.begin(), a.d.end(), 0.0);
                break;
            }
            case Op::Nint: {
                auto& a = stack.back();
                a.val = round_half_to_even(a.val);
                std::fill(a.d.begin(), a.d.end(), 0.0);
                break;
            }
            case Op::Round: {
                auto& a = stack.back();
                a.val = std::round(a.val);
                std::fill(a.d.begin(), a.d.end(), 0.0);
                break;
            }
            case Op::Hypot: {
                Jet b = std::move(stack.back());
                stack.pop_back();
                auto& a = stack.back();
                const double av = a.val, bv = b.val;
                const double hv = std::hypot(av, bv);
                a.val = hv;
                if (hv > 0.0) {
                    for (std::size_t k = 0; k < n_refs; ++k) {
                        a.d[k] = (av * a.d[k] + bv * b.d[k]) / hv;
                    }
                } else {
                    std::fill(a.d.begin(), a.d.end(), 0.0);
                }
                break;
            }
            case Op::Min: {
                Jet b = std::move(stack.back());
                stack.pop_back();
                auto& a = stack.back();
                if (b.val < a.val) a = std::move(b);
                break;
            }
            case Op::Max: {
                Jet b = std::move(stack.back());
                stack.pop_back();
                auto& a = stack.back();
                if (b.val > a.val) a = std::move(b);
                break;
            }
            case Op::Limit: {
                Jet b2 = std::move(stack.back());
                stack.pop_back();
                Jet b1 = std::move(stack.back());
                stack.pop_back();
                auto& xv = stack.back();
                /* SPICE LIMIT(x, a, b) allows either order of bounds (a <= b or b < a). */
                const bool b1_is_lo = (b1.val <= b2.val);
                Jet& lo = b1_is_lo ? b1 : b2;
                Jet& hi = b1_is_lo ? b2 : b1;
                if (xv.val < lo.val) {
                    xv = std::move(lo);
                } else if (xv.val > hi.val) {
                    xv = std::move(hi);
                }
                break;
            }
            case Op::Table: {
                auto& xv = stack.back();
                const auto& tdata = tables_[ins.operand];
                const auto& pts = tdata.points;
                if (xv.val <= pts.front().first) {
                    if (tdata.extrapolate && pts.size() >= 2u && pts[1].first > pts[0].first) {
                        const double slope = (pts[1].second - pts[0].second) / (pts[1].first - pts[0].first);
                        xv.val = pts[0].second + slope * (xv.val - pts[0].first);
                        for (double& dk : xv.d) dk *= slope;
                    } else {
                        xv.val = pts.front().second;
                        std::fill(xv.d.begin(), xv.d.end(), 0.0);
                    }
                } else if (xv.val >= pts.back().first) {
                    if (tdata.extrapolate && pts.size() >= 2u) {
                        const std::size_t m = pts.size();
                        const double dx = pts[m - 1u].first - pts[m - 2u].first;
                        if (dx > 0.0) {
                            const double slope = (pts[m - 1u].second - pts[m - 2u].second) / dx;
                            xv.val = pts[m - 1u].second + slope * (xv.val - pts[m - 1u].first);
                            for (double& dk : xv.d) dk *= slope;
                        } else {
                            xv.val = pts.back().second;
                            std::fill(xv.d.begin(), xv.d.end(), 0.0);
                        }
                    } else {
                        xv.val = pts.back().second;
                        std::fill(xv.d.begin(), xv.d.end(), 0.0);
                    }
                } else {
                    for (std::size_t i = 1; i < pts.size(); ++i) {
                        if (xv.val <= pts[i].first) {
                            const double dx = pts[i].first - pts[i - 1].first;
                            const double dy = pts[i].second - pts[i - 1].second;
                            const double slope = (dx > 0.0) ? (dy / dx) : 0.0;
                            xv.val = (dx > 0.0) ? (pts[i - 1].second + slope * (xv.val - pts[i - 1].first))
                                                : pts[i].second;
                            for (double& dk : xv.d) dk *= slope;
                            break;
                        }
                    }
                }
                break;
            }
        }
        if (!std::isfinite(stack.back().val)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite expression intermediate");
        }
        for (double dk : stack.back().d) {
            if (!std::isfinite(dk)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite expression derivative");
            }
        }
    }

    if (stack.size() != 1u) {
        return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
    }
    out_result.value = stack.back().val;
    out_result.partials = std::move(stack.back().d);
    return Diagnostic::success();
}

}  // namespace spice::devices
