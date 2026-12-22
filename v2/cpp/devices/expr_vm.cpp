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

    /* Parse a SPICE node or branch name inside v(...) or i(...), allowing KiCad/EDA punctuation such as '-'. */
    std::string parse_signal_name() {
        skip_ws();
        const std::size_t start = pos_;
        while (!eof()) {
            const unsigned char c = static_cast<unsigned char>(src_[pos_]);
            if (std::isalnum(c) || c == '_' || c == '.' || c == ':' || c == '$' ||
                c == '/' || c == '[' || c == ']' || c == '#' || c == '@' || c == '%' ||
                c == '-' || c == '+') {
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
            const std::string n1 = parse_signal_name();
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
                const std::string n2 = parse_signal_name();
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
            const std::string br_name = parse_signal_name();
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

        auto parse_variadic_fn = [&](CompiledExpr::Op op,
                                     std::size_t min_args,
                                     std::initializer_list<double> defaults) -> Diagnostic {
            const std::size_t max_args = min_args + defaults.size();
            std::size_t argc = 0u;
            skip_ws();
            if (peek() != ')') {
                while (true) {
                    if (argc >= max_args) {
                        return Diagnostic::error(StatusCode::InvalidArgument, "too many arguments in function " + raw);
                    }
                    if (auto d = parse_ternary(depth + 1); !d.ok()) return d;
                    ++argc;
                    skip_ws();
                    if (peek() == ',') {
                        ++pos_;
                        continue;
                    }
                    break;
                }
            }
            if (peek() != ')') {
                return Diagnostic::error(StatusCode::InvalidArgument, "missing ')' in function " + raw);
            }
            ++pos_;
            if (argc < min_args) {
                return Diagnostic::error(StatusCode::InvalidArgument, "too few arguments in function " + raw);
            }
            std::size_t idx = 0u;
            for (double def_val : defaults) {
                if (min_args + idx >= argc) {
                    if (auto d = emit({CompiledExpr::Op::PushConst, 0, def_val}); !d.ok()) return d;
                }
                ++idx;
            }
            return emit({op, 0, 0.0});
        };
        if (lower == "spice_pulse") return parse_variadic_fn(CompiledExpr::Op::SpicePulse, 6u, {0.0});
        if (lower == "spice_sin") return parse_variadic_fn(CompiledExpr::Op::SpiceSin, 3u, {0.0, 0.0, 0.0});
        if (lower == "spice_exp") return parse_variadic_fn(CompiledExpr::Op::SpiceExp, 2u, {0.0, 1.0, 1.0e30, 1.0});
        if (lower == "spice_sffm") return parse_variadic_fn(CompiledExpr::Op::SpiceSffm, 5u, {});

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

    /* Detect pure-affine form c0 + sum(a_k * x[u_k]) once at compile time for O(n_refs) evaluation. */
    const std::size_t n_refs = expr.referenced_unknowns_.size();
    struct AffineVal {
        double bias{0.0};
        std::vector<double> coeffs;
        bool is_const{true};
    };
    std::vector<AffineVal> stk;
    stk.reserve(16u);
    bool affine_ok = !expr.code_.empty();
    for (const auto& ins : expr.code_) {
        switch (ins.op) {
            case Op::PushConst: {
                AffineVal v{};
                v.bias = ins.imm;
                v.coeffs.assign(n_refs, 0.0);
                v.is_const = true;
                stk.push_back(std::move(v));
                break;
            }
            case Op::PushUnknown: {
                if (ins.operand >= n_refs) {
                    affine_ok = false;
                    break;
                }
                AffineVal v{};
                v.bias = 0.0;
                v.coeffs.assign(n_refs, 0.0);
                v.coeffs[ins.operand] = 1.0;
                v.is_const = false;
                stk.push_back(std::move(v));
                break;
            }
            case Op::Neg: {
                if (stk.empty()) {
                    affine_ok = false;
                    break;
                }
                auto& a = stk.back();
                a.bias = -a.bias;
                for (double& c : a.coeffs) c = -c;
                break;
            }
            case Op::Add:
            case Op::Sub: {
                if (stk.size() < 2u) {
                    affine_ok = false;
                    break;
                }
                AffineVal b = std::move(stk.back());
                stk.pop_back();
                auto& a = stk.back();
                if (ins.op == Op::Add) {
                    a.bias += b.bias;
                    for (std::size_t k = 0; k < n_refs; ++k) a.coeffs[k] += b.coeffs[k];
                } else {
                    a.bias -= b.bias;
                    for (std::size_t k = 0; k < n_refs; ++k) a.coeffs[k] -= b.coeffs[k];
                }
                a.is_const = a.is_const && b.is_const;
                break;
            }
            case Op::Mul: {
                if (stk.size() < 2u) {
                    affine_ok = false;
                    break;
                }
                AffineVal b = std::move(stk.back());
                stk.pop_back();
                auto& a = stk.back();
                if (a.is_const) {
                    const double s = a.bias;
                    a.bias = s * b.bias;
                    for (std::size_t k = 0; k < n_refs; ++k) a.coeffs[k] = s * b.coeffs[k];
                    a.is_const = b.is_const;
                } else if (b.is_const) {
                    const double s = b.bias;
                    a.bias *= s;
                    for (double& c : a.coeffs) c *= s;
                } else {
                    affine_ok = false;
                }
                break;
            }
            case Op::Div: {
                if (stk.size() < 2u) {
                    affine_ok = false;
                    break;
                }
                AffineVal b = std::move(stk.back());
                stk.pop_back();
                auto& a = stk.back();
                if (b.is_const && b.bias != 0.0) {
                    const double inv = 1.0 / b.bias;
                    a.bias *= inv;
                    for (double& c : a.coeffs) c *= inv;
                } else {
                    affine_ok = false;
                }
                break;
            }
            default:
                affine_ok = false;
                break;
        }
        if (!affine_ok) break;
    }
    if (affine_ok && stk.size() == 1u && std::isfinite(stk[0].bias)) {
        bool all_finite = true;
        for (double c : stk[0].coeffs) {
            if (!std::isfinite(c)) {
                all_finite = false;
                break;
            }
        }
        if (all_finite) {
            expr.affine_valid_ = true;
            expr.affine_bias_ = stk[0].bias;
            expr.affine_coeffs_ = std::move(stk[0].coeffs);
        }
    }

    out_expr = std::move(expr);
    return Diagnostic::success();
}

Diagnostic CompiledExpr::evaluate(
    std::span<const double> x,
    double time_s,
    ExprEvalResult& out_result,
    double temperature_k) const {
    const std::size_t n_refs = referenced_unknowns_.size();
    if (affine_valid_) {
        double val = affine_bias_;
        for (std::size_t k = 0; k < n_refs; ++k) {
            const UnknownId u = referenced_unknowns_[k];
            if (u.value >= x.size() || !std::isfinite(x[u.value])) {
                return Diagnostic::error(StatusCode::NumericalFailure, "invalid unknown in expression");
            }
            val += affine_coeffs_[k] * x[u.value];
        }
        if (!std::isfinite(val)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite behavioral expression value");
        }
        out_result.value = val;
        out_result.partials.assign(affine_coeffs_.begin(), affine_coeffs_.end());
        return Diagnostic::success();
    }

    /* Vector-mode forward autodiff with sparse derivative tags in a flat thread-local workspace.
     * d_tag[slot]: -2 = identically zero, k >= 0 = single nonzero partial at ref k stored in
     * single_d[slot], -1 = dense vector in derivs[slot * n_refs .. (slot + 1) * n_refs). */
    struct ExprVmScratch {
        std::vector<double> vals;
        std::vector<double> derivs;
        std::vector<std::int32_t> d_tag;
        std::vector<double> single_d;
        void ensure(std::size_t depth, std::size_t refs) {
            if (vals.size() < depth) vals.resize(depth);
            if (d_tag.size() < depth) d_tag.resize(depth);
            if (single_d.size() < depth) single_d.resize(depth);
            const std::size_t need = depth * refs;
            if (derivs.size() < need) derivs.resize(need);
        }
    };
    thread_local ExprVmScratch s;
    s.ensure(24u, n_refs);
    std::size_t sp = 0u;

    auto deriv_ptr = [&](std::size_t slot) noexcept -> double* {
        return s.derivs.data() + slot * n_refs;
    };
    auto ensure_push = [&]() {
        if (sp + 1u > s.vals.size() || (sp + 1u) * n_refs > s.derivs.size()) {
            s.ensure(std::max<std::size_t>(sp + 1u, s.vals.size() * 2u), n_refs);
        }
    };
    auto push_const = [&](double v) {
        ensure_push();
        s.vals[sp] = v;
        s.d_tag[sp] = -2;
        ++sp;
    };
    auto zero_top_d = [&]() noexcept {
        s.d_tag[sp - 1u] = -2;
    };
    auto materialize = [&](std::size_t slot) noexcept {
        const std::int32_t tag = s.d_tag[slot];
        if (tag == -1) return;
        double* d = deriv_ptr(slot);
        if (n_refs > 0u) std::fill_n(d, n_refs, 0.0);
        if (tag >= 0) {
            d[static_cast<std::size_t>(tag)] = s.single_d[slot];
        }
        s.d_tag[slot] = -1;
    };
    auto copy_slot = [&](std::size_t dst, std::size_t src) noexcept {
        if (dst == src) return;
        s.vals[dst] = s.vals[src];
        const std::int32_t tag = s.d_tag[src];
        s.d_tag[dst] = tag;
        if (tag >= 0) {
            s.single_d[dst] = s.single_d[src];
        } else if (tag == -1 && n_refs > 0u) {
            std::copy_n(deriv_ptr(src), n_refs, deriv_ptr(dst));
        }
    };
    auto scale_slot_d = [&](std::size_t slot, double factor) noexcept {
        const std::int32_t tag = s.d_tag[slot];
        if (tag == -2) return;
        if (tag >= 0) {
            s.single_d[slot] *= factor;
            return;
        }
        double* ad = deriv_ptr(slot);
        for (std::size_t k = 0; k < n_refs; ++k) ad[k] *= factor;
    };
    auto scale_top_d = [&](double factor) noexcept {
        scale_slot_d(sp - 1u, factor);
    };

    for (const auto& ins : code_) {
        switch (ins.op) {
            case Op::PushConst:
                push_const(ins.imm);
                break;
            case Op::PushTime:
                push_const(time_s);
                break;
            case Op::PushTemp:
                push_const(temperature_k - 273.15);
                break;
            case Op::PushUnknown: {
                const UnknownId u = referenced_unknowns_[ins.operand];
                if (u.value >= x.size() || !std::isfinite(x[u.value])) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "invalid unknown in expression");
                }
                ensure_push();
                s.vals[sp] = x[u.value];
                s.d_tag[sp] = static_cast<std::int32_t>(ins.operand);
                s.single_d[sp] = 1.0;
                ++sp;
                break;
            }
            case Op::Neg: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                s.vals[sp - 1u] = -s.vals[sp - 1u];
                scale_top_d(-1.0);
                break;
            }
            case Op::Not: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                s.vals[sp - 1u] = (s.vals[sp - 1u] == 0.0) ? 1.0 : 0.0;
                zero_top_d();
                break;
            }
            case Op::Add:
            case Op::Sub: {
                if (sp < 2u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t ia = sp - 2u, ib = sp - 1u;
                const bool is_add = (ins.op == Op::Add);
                if (is_add) s.vals[ia] += s.vals[ib];
                else s.vals[ia] -= s.vals[ib];
                const std::int32_t ta = s.d_tag[ia];
                const std::int32_t tb = s.d_tag[ib];
                if (tb == -2) {
                    /* keep ia derivative untouched */
                } else if (ta == -2) {
                    s.d_tag[ia] = tb;
                    if (tb >= 0) {
                        s.single_d[ia] = is_add ? s.single_d[ib] : -s.single_d[ib];
                    } else {
                        double* ad = deriv_ptr(ia);
                        const double* bd = deriv_ptr(ib);
                        if (is_add) {
                            if (n_refs > 0u) std::copy_n(bd, n_refs, ad);
                        } else {
                            for (std::size_t k = 0; k < n_refs; ++k) ad[k] = -bd[k];
                        }
                    }
                } else if (ta >= 0 && ta == tb) {
                    s.single_d[ia] = is_add ? (s.single_d[ia] + s.single_d[ib])
                                            : (s.single_d[ia] - s.single_d[ib]);
                } else if (ta == -1 && tb >= 0) {
                    deriv_ptr(ia)[static_cast<std::size_t>(tb)] += is_add ? s.single_d[ib] : -s.single_d[ib];
                } else if (ta >= 0 && tb == -1) {
                    const double saved = s.single_d[ia];
                    double* ad = deriv_ptr(ia);
                    const double* bd = deriv_ptr(ib);
                    if (is_add) {
                        for (std::size_t k = 0; k < n_refs; ++k) ad[k] = bd[k];
                    } else {
                        for (std::size_t k = 0; k < n_refs; ++k) ad[k] = -bd[k];
                    }
                    ad[static_cast<std::size_t>(ta)] += saved;
                    s.d_tag[ia] = -1;
                } else {
                    materialize(ia);
                    materialize(ib);
                    double* ad = deriv_ptr(ia);
                    const double* bd = deriv_ptr(ib);
                    if (is_add) {
                        for (std::size_t k = 0; k < n_refs; ++k) ad[k] += bd[k];
                    } else {
                        for (std::size_t k = 0; k < n_refs; ++k) ad[k] -= bd[k];
                    }
                }
                --sp;
                break;
            }
            case Op::Mul: {
                if (sp < 2u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t ia = sp - 2u, ib = sp - 1u;
                const double av = s.vals[ia], bv = s.vals[ib];
                s.vals[ia] = av * bv;
                const std::int32_t ta = s.d_tag[ia];
                const std::int32_t tb = s.d_tag[ib];
                if (ta == -2 && tb == -2) {
                    /* stays zero */
                } else if (tb == -2) {
                    scale_slot_d(ia, bv);
                } else if (ta == -2) {
                    s.d_tag[ia] = tb;
                    if (tb >= 0) {
                        s.single_d[ia] = av * s.single_d[ib];
                    } else {
                        double* ad = deriv_ptr(ia);
                        const double* bd = deriv_ptr(ib);
                        for (std::size_t k = 0; k < n_refs; ++k) ad[k] = av * bd[k];
                    }
                } else if (ta >= 0 && ta == tb) {
                    s.single_d[ia] = s.single_d[ia] * bv + av * s.single_d[ib];
                } else {
                    materialize(ia);
                    materialize(ib);
                    double* ad = deriv_ptr(ia);
                    const double* bd = deriv_ptr(ib);
                    for (std::size_t k = 0; k < n_refs; ++k) ad[k] = ad[k] * bv + av * bd[k];
                }
                --sp;
                break;
            }
            case Op::Div: {
                if (sp < 2u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t ia = sp - 2u, ib = sp - 1u;
                if (s.vals[ib] == 0.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "division by zero in expression");
                }
                const double av = s.vals[ia], bv = s.vals[ib];
                s.vals[ia] = av / bv;
                const std::int32_t ta = s.d_tag[ia];
                const std::int32_t tb = s.d_tag[ib];
                if (ta == -2 && tb == -2) {
                    /* stays zero */
                } else if (tb == -2) {
                    scale_slot_d(ia, 1.0 / bv);
                } else if (ta == -2) {
                    const double factor = -av / (bv * bv);
                    s.d_tag[ia] = tb;
                    if (tb >= 0) {
                        s.single_d[ia] = factor * s.single_d[ib];
                    } else {
                        double* ad = deriv_ptr(ia);
                        const double* bd = deriv_ptr(ib);
                        for (std::size_t k = 0; k < n_refs; ++k) ad[k] = factor * bd[k];
                    }
                } else if (ta >= 0 && ta == tb) {
                    const double inv_b2 = 1.0 / (bv * bv);
                    s.single_d[ia] = (s.single_d[ia] * bv - av * s.single_d[ib]) * inv_b2;
                } else {
                    materialize(ia);
                    materialize(ib);
                    const double inv_b2 = 1.0 / (bv * bv);
                    double* ad = deriv_ptr(ia);
                    const double* bd = deriv_ptr(ib);
                    for (std::size_t k = 0; k < n_refs; ++k) {
                        ad[k] = (ad[k] * bv - av * bd[k]) * inv_b2;
                    }
                }
                --sp;
                break;
            }
            case Op::Pow: {
                if (sp < 2u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t ia = sp - 2u, ib = sp - 1u;
                const double av = s.vals[ia], bv = s.vals[ib];
                const double pv = std::pow(av, bv);
                if (!std::isfinite(pv)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite pow() in expression");
                }
                s.vals[ia] = pv;
                const double d_da = (bv == 0.0) ? 0.0 : bv * std::pow(av, bv - 1.0);
                if (s.d_tag[ib] == -2) {
                    if (s.d_tag[ia] != -2) {
                        if (!std::isfinite(d_da)) {
                            return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite pow() derivative");
                        }
                        scale_slot_d(ia, d_da);
                    }
                } else {
                    materialize(ia);
                    materialize(ib);
                    double* ad = deriv_ptr(ia);
                    const double* bd = deriv_ptr(ib);
                    bool b_has_deriv = false;
                    for (std::size_t k = 0; k < n_refs; ++k) {
                        if (bd[k] != 0.0) { b_has_deriv = true; break; }
                    }
                    const double d_db = b_has_deriv ? (pv * std::log(av)) : 0.0;
                    if (!std::isfinite(d_da) || (b_has_deriv && !std::isfinite(d_db))) {
                        return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite pow() derivative");
                    }
                    for (std::size_t k = 0; k < n_refs; ++k) {
                        ad[k] = d_da * ad[k] + (b_has_deriv ? d_db * bd[k] : 0.0);
                    }
                }
                --sp;
                break;
            }
            case Op::Pwr: {
                if (sp < 2u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t ia = sp - 2u, ib = sp - 1u;
                const double abs_a = std::abs(s.vals[ia]);
                const double sgn_a = (s.vals[ia] > 0.0) ? 1.0 : ((s.vals[ia] < 0.0) ? -1.0 : 0.0);
                const double bv = s.vals[ib];
                const double pv = std::pow(abs_a, bv);
                if (!std::isfinite(pv)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite pwr() in expression");
                }
                s.vals[ia] = pv;
                const double d_da = (bv == 0.0 || abs_a == 0.0) ? 0.0 : sgn_a * bv * std::pow(abs_a, bv - 1.0);
                if (s.d_tag[ib] == -2) {
                    scale_slot_d(ia, d_da);
                } else {
                    materialize(ia);
                    materialize(ib);
                    double* ad = deriv_ptr(ia);
                    const double* bd = deriv_ptr(ib);
                    bool b_has_deriv = false;
                    for (std::size_t k = 0; k < n_refs; ++k) {
                        if (bd[k] != 0.0) { b_has_deriv = true; break; }
                    }
                    const double d_db = (b_has_deriv && abs_a > 0.0) ? (pv * std::log(abs_a)) : 0.0;
                    for (std::size_t k = 0; k < n_refs; ++k) {
                        ad[k] = d_da * ad[k] + (b_has_deriv ? d_db * bd[k] : 0.0);
                    }
                }
                --sp;
                break;
            }
            case Op::Pwrs: {
                if (sp < 2u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t ia = sp - 2u, ib = sp - 1u;
                const double abs_a = std::abs(s.vals[ia]);
                const double sgn_a = (s.vals[ia] > 0.0) ? 1.0 : ((s.vals[ia] < 0.0) ? -1.0 : 0.0);
                const double bv = s.vals[ib];
                const double mag = std::pow(abs_a, bv);
                const double pv = sgn_a * mag;
                if (!std::isfinite(pv)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite pwrs() in expression");
                }
                s.vals[ia] = pv;
                const double d_da = (bv == 0.0 || abs_a == 0.0) ? 0.0 : bv * std::pow(abs_a, bv - 1.0);
                if (s.d_tag[ib] == -2) {
                    scale_slot_d(ia, d_da);
                } else {
                    materialize(ia);
                    materialize(ib);
                    double* ad = deriv_ptr(ia);
                    const double* bd = deriv_ptr(ib);
                    bool b_has_deriv = false;
                    for (std::size_t k = 0; k < n_refs; ++k) {
                        if (bd[k] != 0.0) { b_has_deriv = true; break; }
                    }
                    const double d_db = (b_has_deriv && abs_a > 0.0) ? (pv * std::log(abs_a)) : 0.0;
                    for (std::size_t k = 0; k < n_refs; ++k) {
                        ad[k] = d_da * ad[k] + (b_has_deriv ? d_db * bd[k] : 0.0);
                    }
                }
                --sp;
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
                if (sp < 2u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t ia = sp - 2u, ib = sp - 1u;
                const double av = s.vals[ia], bv = s.vals[ib];
                bool res = false;
                switch (ins.op) {
                    case Op::Lt: res = av < bv; break;
                    case Op::Le: res = av <= bv; break;
                    case Op::Gt: res = av > bv; break;
                    case Op::Ge: res = av >= bv; break;
                    case Op::Eq: res = av == bv; break;
                    case Op::Ne: res = av != bv; break;
                    case Op::And: res = (av != 0.0) && (bv != 0.0); break;
                    case Op::Or: res = (av != 0.0) || (bv != 0.0); break;
                    default: break;
                }
                s.vals[ia] = res ? 1.0 : 0.0;
                --sp;
                zero_top_d();
                break;
            }
            case Op::Select: {
                if (sp < 3u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t ic = sp - 3u, it = sp - 2u, iff = sp - 1u;
                const std::size_t src = (s.vals[ic] != 0.0) ? it : iff;
                copy_slot(ic, src);
                sp -= 2u;
                break;
            }
            case Op::Sin: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                const double c = std::cos(av);
                av = std::sin(av);
                scale_top_d(c);
                break;
            }
            case Op::Cos: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                const double sn = -std::sin(av);
                av = std::cos(av);
                scale_top_d(sn);
                break;
            }
            case Op::Tan: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                const double c = std::cos(av);
                const double sec2 = 1.0 / (c * c);
                av = std::tan(av);
                if (!std::isfinite(av) || !std::isfinite(sec2)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "tan() singularity");
                }
                scale_top_d(sec2);
                break;
            }
            case Op::Asin: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                if (av < -1.0 || av > 1.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "asin() domain error");
                }
                const double denom = std::sqrt(std::max(1e-30, 1.0 - av * av));
                av = std::asin(av);
                scale_top_d(1.0 / denom);
                break;
            }
            case Op::Acos: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                if (av < -1.0 || av > 1.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "acos() domain error");
                }
                const double denom = std::sqrt(std::max(1e-30, 1.0 - av * av));
                av = std::acos(av);
                scale_top_d(-1.0 / denom);
                break;
            }
            case Op::Atan: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                const double slope = 1.0 / (1.0 + av * av);
                av = std::atan(av);
                scale_top_d(slope);
                break;
            }
            case Op::Atan2: {
                if (sp < 2u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t iy = sp - 2u, ix = sp - 1u;
                const double y0 = s.vals[iy], x0 = s.vals[ix];
                const double r2 = y0 * y0 + x0 * x0;
                if (r2 == 0.0) {
                    s.vals[iy] = 0.0;
                    s.d_tag[iy] = -2;
                } else {
                    s.vals[iy] = std::atan2(y0, x0);
                    if (s.d_tag[iy] != -2 || s.d_tag[ix] != -2) {
                        materialize(iy);
                        materialize(ix);
                        double* yd = deriv_ptr(iy);
                        const double* xd = deriv_ptr(ix);
                        for (std::size_t k = 0; k < n_refs; ++k) {
                            yd[k] = (x0 * yd[k] - y0 * xd[k]) / r2;
                        }
                    }
                }
                --sp;
                break;
            }
            case Op::Sinh: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                const double ch = std::cosh(av);
                av = std::sinh(av);
                scale_top_d(ch);
                break;
            }
            case Op::Cosh: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                const double sh = std::sinh(av);
                av = std::cosh(av);
                scale_top_d(sh);
                break;
            }
            case Op::Tanh: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                const double th = std::tanh(av);
                const double sech2 = 1.0 - th * th;
                av = th;
                scale_top_d(sech2);
                break;
            }
            case Op::Asinh: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                const double inv = 1.0 / std::hypot(1.0, av);
                av = std::asinh(av);
                scale_top_d(inv);
                break;
            }
            case Op::Acosh: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                if (av < 1.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "acosh() domain error (x < 1)");
                }
                const double denom = std::sqrt(std::max(1.0e-30, av * av - 1.0));
                av = std::acosh(av);
                scale_top_d(1.0 / denom);
                break;
            }
            case Op::Atanh: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                if (std::abs(av) >= 1.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "atanh() domain error (|x| >= 1)");
                }
                const double inv = 1.0 / std::max(1.0e-30, 1.0 - av * av);
                av = std::atanh(av);
                scale_top_d(inv);
                break;
            }
            case Op::Exp: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                if (av > 700.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "exp() overflow in expression");
                }
                const double ev = std::exp(av);
                av = ev;
                scale_top_d(ev);
                break;
            }
            case Op::Log: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                if (av <= 0.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "log() domain error (x <= 0)");
                }
                const double inv = 1.0 / av;
                av = std::log(av);
                scale_top_d(inv);
                break;
            }
            case Op::Log10: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                if (av <= 0.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "log10() domain error (x <= 0)");
                }
                const double inv = 1.0 / (av * std::numbers::ln10);
                av = std::log10(av);
                scale_top_d(inv);
                break;
            }
            case Op::Db: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                const double mag = std::max(1.0e-30, std::abs(av));
                const double sgn = (av < 0.0) ? -1.0 : ((av > 0.0) ? 1.0 : 0.0);
                const double slope = (20.0 / (mag * std::numbers::ln10)) * sgn;
                av = 20.0 * std::log10(mag);
                scale_top_d(slope);
                break;
            }
            case Op::Sqrt: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                if (av < 0.0) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "sqrt() domain error (x < 0)");
                }
                const double sv = std::sqrt(av);
                const double slope = (sv > 0.0) ? (0.5 / sv) : 0.0;
                av = sv;
                scale_top_d(slope);
                break;
            }
            case Op::Abs: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                const double sgn = (av > 0.0) ? 1.0 : ((av < 0.0) ? -1.0 : 0.0);
                av = std::abs(av);
                scale_top_d(sgn);
                break;
            }
            case Op::Sgn: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                av = (av > 0.0) ? 1.0 : ((av < 0.0) ? -1.0 : 0.0);
                zero_top_d();
                break;
            }
            case Op::Step: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                av = (av > 0.0) ? 1.0 : ((av < 0.0) ? 0.0 : 0.5);
                zero_top_d();
                break;
            }
            case Op::Uramp: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                if (av <= 0.0) {
                    av = 0.0;
                    zero_top_d();
                }
                break;
            }
            case Op::Sqr: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                const double slope = 2.0 * av;
                av *= av;
                scale_top_d(slope);
                break;
            }
            case Op::U2: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& av = s.vals[sp - 1u];
                if (av <= 0.0) {
                    av = 0.0;
                    zero_top_d();
                } else if (av >= 1.0) {
                    av = 1.0;
                    zero_top_d();
                }
                break;
            }
            case Op::Eq0: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                s.vals[sp - 1u] = (s.vals[sp - 1u] == 0.0) ? 1.0 : 0.0;
                zero_top_d();
                break;
            }
            case Op::Ne0: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                s.vals[sp - 1u] = (s.vals[sp - 1u] != 0.0) ? 1.0 : 0.0;
                zero_top_d();
                break;
            }
            case Op::Gt0: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                s.vals[sp - 1u] = (s.vals[sp - 1u] > 0.0) ? 1.0 : 0.0;
                zero_top_d();
                break;
            }
            case Op::Ge0: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                s.vals[sp - 1u] = (s.vals[sp - 1u] >= 0.0) ? 1.0 : 0.0;
                zero_top_d();
                break;
            }
            case Op::Lt0: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                s.vals[sp - 1u] = (s.vals[sp - 1u] < 0.0) ? 1.0 : 0.0;
                zero_top_d();
                break;
            }
            case Op::Le0: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                s.vals[sp - 1u] = (s.vals[sp - 1u] <= 0.0) ? 1.0 : 0.0;
                zero_top_d();
                break;
            }
            case Op::Floor: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                s.vals[sp - 1u] = std::floor(s.vals[sp - 1u]);
                zero_top_d();
                break;
            }
            case Op::Ceil: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                s.vals[sp - 1u] = std::ceil(s.vals[sp - 1u]);
                zero_top_d();
                break;
            }
            case Op::Trunc: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                s.vals[sp - 1u] = std::trunc(s.vals[sp - 1u]);
                zero_top_d();
                break;
            }
            case Op::Nint: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                s.vals[sp - 1u] = round_half_to_even(s.vals[sp - 1u]);
                zero_top_d();
                break;
            }
            case Op::Round: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                s.vals[sp - 1u] = std::round(s.vals[sp - 1u]);
                zero_top_d();
                break;
            }
            case Op::Hypot: {
                if (sp < 2u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t ia = sp - 2u, ib = sp - 1u;
                const double av = s.vals[ia], bv = s.vals[ib];
                const double hv = std::hypot(av, bv);
                s.vals[ia] = hv;
                if (hv == 0.0) {
                    s.d_tag[ia] = -2;
                } else if (s.d_tag[ia] != -2 || s.d_tag[ib] != -2) {
                    materialize(ia);
                    materialize(ib);
                    double* ad = deriv_ptr(ia);
                    const double* bd = deriv_ptr(ib);
                    for (std::size_t k = 0; k < n_refs; ++k) {
                        ad[k] = (av * ad[k] + bv * bd[k]) / hv;
                    }
                }
                --sp;
                break;
            }
            case Op::Min: {
                if (sp < 2u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t ia = sp - 2u, ib = sp - 1u;
                if (s.vals[ib] < s.vals[ia]) {
                    copy_slot(ia, ib);
                }
                --sp;
                break;
            }
            case Op::Max: {
                if (sp < 2u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t ia = sp - 2u, ib = sp - 1u;
                if (s.vals[ib] > s.vals[ia]) {
                    copy_slot(ia, ib);
                }
                --sp;
                break;
            }
            case Op::Limit: {
                if (sp < 3u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t ix = sp - 3u, i1 = sp - 2u, i2 = sp - 1u;
                /* SPICE LIMIT(x, a, b) allows either order of bounds (a <= b or b < a). */
                const bool b1_is_lo = (s.vals[i1] <= s.vals[i2]);
                const std::size_t lo = b1_is_lo ? i1 : i2;
                const std::size_t hi = b1_is_lo ? i2 : i1;
                if (s.vals[ix] < s.vals[lo]) {
                    copy_slot(ix, lo);
                } else if (s.vals[ix] > s.vals[hi]) {
                    copy_slot(ix, hi);
                }
                sp -= 2u;
                break;
            }
            case Op::SpicePulse: {
                if (sp < 7u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t i0 = sp - 7u;
                const double v1 = s.vals[i0];
                const double v2 = s.vals[i0 + 1u];
                const double td = s.vals[i0 + 2u];
                const double tr = s.vals[i0 + 3u];
                const double tf = s.vals[i0 + 4u];
                const double pw = s.vals[i0 + 5u];
                const double per = s.vals[i0 + 6u];
                double w = 0.0;
                if (time_s > td) {
                    double t = time_s - td;
                    if (per > 0.0) {
                        t = std::fmod(t, per);
                        if (t < 0.0) t += per;
                    }
                    if (tr > 0.0 && t < tr) {
                        w = t / tr;
                    } else if (t < tr + pw) {
                        w = 1.0;
                    } else if (tf > 0.0 && t < tr + pw + tf) {
                        w = 1.0 - (t - (tr + pw)) / tf;
                    }
                }
                s.vals[i0] = (1.0 - w) * v1 + w * v2;
                if (s.d_tag[i0] != -2 || s.d_tag[i0 + 1u] != -2) {
                    materialize(i0);
                    materialize(i0 + 1u);
                    double* d0 = deriv_ptr(i0);
                    const double* d1 = deriv_ptr(i0 + 1u);
                    for (std::size_t k = 0; k < n_refs; ++k) {
                        d0[k] = (1.0 - w) * d0[k] + w * d1[k];
                    }
                }
                sp -= 6u;
                break;
            }
            case Op::SpiceSin: {
                if (sp < 6u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t i0 = sp - 6u;
                const double v0 = s.vals[i0];
                const double va = s.vals[i0 + 1u];
                const double freq = s.vals[i0 + 2u];
                const double td = s.vals[i0 + 3u];
                const double theta = s.vals[i0 + 4u];
                const double phi_rad = s.vals[i0 + 5u] * (std::numbers::pi / 180.0);
                double k_sin = std::sin(phi_rad);
                if (time_s >= td) {
                    const double dt = time_s - td;
                    k_sin = std::exp(-theta * dt) * std::sin(2.0 * std::numbers::pi * freq * dt + phi_rad);
                }
                s.vals[i0] = v0 + k_sin * va;
                if (s.d_tag[i0] != -2 || s.d_tag[i0 + 1u] != -2) {
                    materialize(i0);
                    materialize(i0 + 1u);
                    double* d0 = deriv_ptr(i0);
                    const double* d1 = deriv_ptr(i0 + 1u);
                    for (std::size_t k = 0; k < n_refs; ++k) {
                        d0[k] = d0[k] + k_sin * d1[k];
                    }
                }
                sp -= 5u;
                break;
            }
            case Op::SpiceExp: {
                if (sp < 6u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t i0 = sp - 6u;
                const double v1 = s.vals[i0];
                const double v2 = s.vals[i0 + 1u];
                const double td1 = s.vals[i0 + 2u];
                const double tau1 = s.vals[i0 + 3u];
                const double td2 = s.vals[i0 + 4u];
                const double tau2 = s.vals[i0 + 5u];
                double g = 0.0;
                if (time_s > td1) {
                    const double rise = (tau1 > 0.0) ? (1.0 - std::exp(-(time_s - td1) / tau1)) : 1.0;
                    g = rise;
                    if (time_s > td2) {
                        const double fall = (tau2 > 0.0) ? (1.0 - std::exp(-(time_s - td2) / tau2)) : 1.0;
                        g -= fall;
                    }
                }
                s.vals[i0] = (1.0 - g) * v1 + g * v2;
                if (s.d_tag[i0] != -2 || s.d_tag[i0 + 1u] != -2) {
                    materialize(i0);
                    materialize(i0 + 1u);
                    double* d0 = deriv_ptr(i0);
                    const double* d1 = deriv_ptr(i0 + 1u);
                    for (std::size_t k = 0; k < n_refs; ++k) {
                        d0[k] = (1.0 - g) * d0[k] + g * d1[k];
                    }
                }
                sp -= 5u;
                break;
            }
            case Op::SpiceSffm: {
                if (sp < 5u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                const std::size_t i0 = sp - 5u;
                const double v0 = s.vals[i0];
                const double va = s.vals[i0 + 1u];
                const double fc = s.vals[i0 + 2u];
                const double mdi = s.vals[i0 + 3u];
                const double fm = s.vals[i0 + 4u];
                constexpr double kTwoPi = 2.0 * std::numbers::pi;
                const double k_sffm = std::sin(kTwoPi * fc * time_s + mdi * std::sin(kTwoPi * fm * time_s));
                s.vals[i0] = v0 + k_sffm * va;
                if (s.d_tag[i0] != -2 || s.d_tag[i0 + 1u] != -2) {
                    materialize(i0);
                    materialize(i0 + 1u);
                    double* d0 = deriv_ptr(i0);
                    const double* d1 = deriv_ptr(i0 + 1u);
                    for (std::size_t k = 0; k < n_refs; ++k) {
                        d0[k] = d0[k] + k_sffm * d1[k];
                    }
                }
                sp -= 4u;
                break;
            }
            case Op::Table: {
                if (sp < 1u) return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
                double& xv = s.vals[sp - 1u];
                const auto& tdata = tables_[ins.operand];
                const auto& pts = tdata.points;
                if (xv <= pts.front().first) {
                    if (tdata.extrapolate && pts.size() >= 2u && pts[1].first > pts[0].first) {
                        const double slope = (pts[1].second - pts[0].second) / (pts[1].first - pts[0].first);
                        xv = pts[0].second + slope * (xv - pts[0].first);
                        scale_top_d(slope);
                    } else {
                        xv = pts.front().second;
                        zero_top_d();
                    }
                } else if (xv >= pts.back().first) {
                    if (tdata.extrapolate && pts.size() >= 2u) {
                        const std::size_t m = pts.size();
                        const double dx = pts[m - 1u].first - pts[m - 2u].first;
                        if (dx > 0.0) {
                            const double slope = (pts[m - 1u].second - pts[m - 2u].second) / dx;
                            xv = pts[m - 1u].second + slope * (xv - pts[m - 1u].first);
                            scale_top_d(slope);
                        } else {
                            xv = pts.back().second;
                            zero_top_d();
                        }
                    } else {
                        xv = pts.back().second;
                        zero_top_d();
                    }
                } else {
                    for (std::size_t i = 1; i < pts.size(); ++i) {
                        if (xv <= pts[i].first) {
                            const double dx = pts[i].first - pts[i - 1].first;
                            const double dy = pts[i].second - pts[i - 1].second;
                            const double slope = (dx > 0.0) ? (dy / dx) : 0.0;
                            xv = (dx > 0.0) ? (pts[i - 1].second + slope * (xv - pts[i - 1].first))
                                            : pts[i].second;
                            scale_top_d(slope);
                            break;
                        }
                    }
                }
                break;
            }
        }
        if (sp == 0u || !std::isfinite(s.vals[sp - 1u])) {
            return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite expression intermediate");
        }
    }

    if (sp != 1u) {
        return Diagnostic::error(StatusCode::InvalidArgument, "malformed expression bytecode stack");
    }
    out_result.value = s.vals[0];
    out_result.partials.assign(n_refs, 0.0);
    const std::int32_t top_tag = s.d_tag[0];
    if (top_tag >= 0) {
        if (!std::isfinite(s.single_d[0])) {
            return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite expression derivative");
        }
        out_result.partials[static_cast<std::size_t>(top_tag)] = s.single_d[0];
    } else if (top_tag == -1) {
        for (std::size_t k = 0; k < n_refs; ++k) {
            if (!std::isfinite(s.derivs[k])) {
                return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite expression derivative");
            }
            out_result.partials[k] = s.derivs[k];
        }
    }
    return Diagnostic::success();
}

}  // namespace spice::devices
