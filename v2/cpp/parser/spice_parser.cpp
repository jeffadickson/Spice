#include "parser/spice_parser.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <complex>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numbers>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <functional>
#include <unordered_set>
#include <utility>
#include <vector>

namespace spice::parser {

namespace {

using core::Circuit;
using core::Diagnostic;
using core::NodeId;
using core::StatusCode;

struct LogicalLine {
    std::size_t line_no{0};
    std::string text;
    std::string base_dir{};
};

struct SplicedPass1Collector {
    std::vector<LogicalLine>* remaining{nullptr};
    std::vector<LogicalLine>* deferred_params{nullptr};
    std::vector<LogicalLine>* deferred_models{nullptr};
};

struct BaseDirGuard {
    std::string& slot;
    std::string prev;
    bool active{false};
    BaseDirGuard(std::string& target, const std::string& next_dir)
        : slot(target), prev(target), active(!next_dir.empty()) {
        if (active) slot = next_dir;
    }
    ~BaseDirGuard() {
        if (active) slot = std::move(prev);
    }
    BaseDirGuard(const BaseDirGuard&) = delete;
    BaseDirGuard& operator=(const BaseDirGuard&) = delete;
};

std::string to_lower(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string trim(std::string_view sv) {
    std::size_t a = 0;
    while (a < sv.size() && std::isspace(static_cast<unsigned char>(sv[a]))) ++a;
    std::size_t b = sv.size();
    while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1u]))) --b;
    return std::string(sv.substr(a, b - a));
}

Diagnostic line_err(std::size_t line_no, StatusCode code, const std::string& msg) {
    return Diagnostic::error(code, "line " + std::to_string(line_no) + ": " + msg);
}

std::string strip_inline_comment(const std::string& line) {
    bool in_quote = false;
    bool in_brace = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '"' || c == '\'') in_quote = !in_quote;
        else if (!in_quote && c == '{') in_brace = true;
        else if (!in_quote && c == '}') in_brace = false;
        else if (!in_quote && !in_brace && c == ';') return line.substr(0, i);
        else if (!in_quote && !in_brace && c == '$' &&
                 i > 0u && std::isspace(static_cast<unsigned char>(line[i - 1u])) &&
                 (i + 1u >= line.size() || std::isspace(static_cast<unsigned char>(line[i + 1u])) || line[i + 1u] == '$')) {
            return line.substr(0, i);
        }
    }
    return line;
}

/* Preprocess raw SPICE text into logical lines (handling + continuations and * comments). */
void preprocess_lines(const std::string& text, std::string& out_title, std::vector<LogicalLine>& out_lines) {
    out_lines.clear();
    out_title.clear();

    std::istringstream iss(text);
    std::string raw;
    std::size_t line_no = 0;
    bool title_consumed = false;
    while (std::getline(iss, raw)) {
        ++line_no;
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        const std::string trimmed = trim(raw);

        if (!title_consumed) {
            title_consumed = true;
            if (!trimmed.empty() && trimmed[0] != '.' && trimmed[0] != '*') {
                out_title = trimmed;
                continue;
            }
            if (trimmed.empty()) {
                continue;
            }
        }

        if (trimmed.empty() || trimmed[0] == '*') continue;
        const std::string no_comment = trim(strip_inline_comment(trimmed));
        if (no_comment.empty()) continue;

        if (no_comment[0] == '+' && !out_lines.empty()) {
            out_lines.back().text.push_back(' ');
            out_lines.back().text += trim(no_comment.substr(1u));
        } else {
            out_lines.push_back(LogicalLine{line_no, no_comment});
        }
    }
}

/*
 * Tokenize a SPICE line while keeping braced `{expr}`, quoted `"..."`, and
 * parenthesized `( ... )` groups intact when needed.
 */
std::vector<std::string> tokenize_spice_line(const std::string& line) {
    std::vector<std::string> tokens;
    std::size_t i = 0;
    const std::size_t n = line.size();
    while (i < n) {
        while (i < n && (std::isspace(static_cast<unsigned char>(line[i])) || line[i] == ',')) ++i;
        if (i >= n) break;

        std::string tok;
        int paren_depth = 0;
        int brace_depth = 0;
        char quote_char = '\0';
        while (i < n) {
            const char c = line[i];
            if (quote_char != '\0') {
                tok.push_back(c);
                if (c == quote_char) quote_char = '\0';
                ++i;
                continue;
            }
            if (c == '"' || c == '\'') {
                quote_char = c;
                tok.push_back(c);
                ++i;
                continue;
            }
            if (c == '{') {
                ++brace_depth;
                tok.push_back(c);
                ++i;
                continue;
            }
            if (c == '}') {
                if (brace_depth > 0) --brace_depth;
                tok.push_back(c);
                ++i;
                continue;
            }
            if (c == '(') {
                ++paren_depth;
                tok.push_back(c);
                ++i;
                continue;
            }
            if (c == ')') {
                if (paren_depth > 0) --paren_depth;
                tok.push_back(c);
                ++i;
                continue;
            }
            if (paren_depth == 0 && brace_depth == 0 &&
                (std::isspace(static_cast<unsigned char>(c)) || c == ',')) {
                break;
            }
            tok.push_back(c);
            ++i;
        }
        if (!tok.empty()) tokens.push_back(std::move(tok));
    }

    /* Coalesce SPICE assignment spacing: 'key = val', 'key= val', 'key =val', 'v(x) = val' -> 'key=val'
     * without affecting comparison operators (==, !=, <=, >=) or general parenthesized expressions. */
    auto is_assign_lhs = [](const std::string& s) {
        if (s.empty()) return false;
        if (s.size() >= 4u && (s[0] == 'v' || s[0] == 'V' || s[0] == 'i' || s[0] == 'I') &&
            s[1] == '(' && s.back() == ')') {
            return true;
        }
        if (!(std::isalpha(static_cast<unsigned char>(s[0])) || s[0] == '_')) return false;
        for (char ch : s) {
            if (!(std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '.')) return false;
        }
        return true;
    };
    std::vector<std::string> merged;
    merged.reserve(tokens.size());
    for (std::size_t k = 0; k < tokens.size(); ++k) {
        const std::string& cur = tokens[k];
        if (k + 2u < tokens.size() && tokens[k + 1u] == "=" && is_assign_lhs(cur)) {
            merged.push_back(cur + "=" + tokens[k + 2u]);
            k += 2u;
        } else if (k + 1u < tokens.size() && cur.size() > 1u && cur.back() == '=' &&
                   is_assign_lhs(cur.substr(0, cur.size() - 1u))) {
            merged.push_back(cur + tokens[k + 1u]);
            ++k;
        } else if (k + 1u < tokens.size() && tokens[k + 1u].size() > 1u &&
                   tokens[k + 1u].front() == '=' && tokens[k + 1u][1u] != '=' && is_assign_lhs(cur)) {
            merged.push_back(cur + tokens[k + 1u]);
            ++k;
        } else {
            merged.push_back(cur);
        }
    }
    return merged;
}

std::string unquote(std::string_view sv) {
    if (sv.size() >= 2u && ((sv.front() == '"' && sv.back() == '"') ||
                            (sv.front() == '\'' && sv.back() == '\''))) {
        return std::string(sv.substr(1u, sv.size() - 2u));
    }
    return std::string(sv);
}

/* Parse a SPICE number with optional engineering suffix (f, p, n, u, m, k, meg, g, t). */
bool parse_spice_number_prefix(std::string_view sv, std::size_t& pos, double& out_val) {
    const std::size_t start = pos;
    const std::size_t n = sv.size();
    bool saw_digit = false;
    while (pos < n && std::isdigit(static_cast<unsigned char>(sv[pos]))) {
        saw_digit = true;
        ++pos;
    }
    if (pos < n && sv[pos] == '.') {
        ++pos;
        while (pos < n && std::isdigit(static_cast<unsigned char>(sv[pos]))) {
            saw_digit = true;
            ++pos;
        }
    }
    if (!saw_digit) {
        pos = start;
        return false;
    }
    if (pos < n && (sv[pos] == 'e' || sv[pos] == 'E')) {
        const std::size_t exp_pos = pos;
        ++pos;
        if (pos < n && (sv[pos] == '+' || sv[pos] == '-')) ++pos;
        std::size_t dstart = pos;
        while (pos < n && std::isdigit(static_cast<unsigned char>(sv[pos]))) ++pos;
        if (pos == dstart) pos = exp_pos;
    }

    const std::string num_str(sv.substr(start, pos - start));
    char* endptr = nullptr;
    double val = std::strtod(num_str.c_str(), &endptr);
    if (endptr == num_str.c_str() || !std::isfinite(val)) {
        pos = start;
        return false;
    }

    /* Optional engineering suffix (only alphabetic characters immediately following). */
    const std::size_t suf_start = pos;
    while (pos < n && std::isalpha(static_cast<unsigned char>(sv[pos]))) ++pos;
    if (pos > suf_start) {
        const std::string suf = to_lower(sv.substr(suf_start, pos - suf_start));
        double mult = 1.0;
        if (suf.rfind("meg", 0) == 0) mult = 1.0e6;
        else if (suf.rfind("mil", 0) == 0) mult = 25.4e-6;
        else if (suf[0] == 'f') mult = 1.0e-15;
        else if (suf[0] == 'p') mult = 1.0e-12;
        else if (suf[0] == 'n') mult = 1.0e-9;
        else if (suf[0] == 'u') mult = 1.0e-6;
        else if (suf[0] == 'm') mult = 1.0e-3;
        else if (suf[0] == 'k') mult = 1.0e3;
        else if (suf[0] == 'g') mult = 1.0e9;
        else if (suf[0] == 't') mult = 1.0e12;
        else if (suf == "v" || suf == "volt" || suf == "volts" ||
                 suf == "a" || suf == "amp" || suf == "amps" ||
                 suf == "hz" || suf == "ohm" || suf == "ohms" ||
                 suf == "h" || suf == "henry" ||
                 suf == "s" || suf == "sec" || suf == "secs" ||
                 suf == "w" || suf == "watt" || suf == "watts" ||
                 suf == "deg" || suf == "rad") {
            mult = 1.0;
        } else {
            pos = start;
            return false;
        }
        val *= mult;
    }
    out_val = val;
    return std::isfinite(out_val);
}

using ParamMap = std::unordered_map<std::string, double>;

struct UserFuncDef {
    std::vector<std::string> params;
    std::string body;
};
using UserFuncMap = std::unordered_map<std::string, UserFuncDef>;

thread_local const UserFuncMap* g_active_user_funcs = nullptr;

struct ActiveFuncsGuard {
    const UserFuncMap* prev;
    explicit ActiveFuncsGuard(const UserFuncMap* cur) noexcept : prev(g_active_user_funcs) {
        g_active_user_funcs = cur;
    }
    ~ActiveFuncsGuard() noexcept { g_active_user_funcs = prev; }
};

/* Compile-time constant expression evaluator for .PARAM, .FUNC, .IF, and {expr} values. */
class ParamExprParser {
public:
    static constexpr int kMaxFuncDepth = 16;

    ParamExprParser(std::string_view src, const ParamMap& params, int depth = 0)
        : src_(src), params_(params), depth_(depth) {}

    bool parse(double& out_val, std::string& out_err) {
        skip_ws();
        if (!parse_ternary(out_val, out_err)) return false;
        skip_ws();
        if (pos_ != src_.size()) {
            out_err = "unexpected trailing characters '" + std::string(src_.substr(pos_)) + "'";
            return false;
        }
        if (!std::isfinite(out_val)) {
            out_err = "parameter expression evaluated to non-finite value";
            return false;
        }
        return true;
    }

private:
    void skip_ws() {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) ++pos_;
    }

    bool parse_ternary(double& out, std::string& err) {
        if (!parse_or(out, err)) return false;
        skip_ws();
        if (pos_ < src_.size() && src_[pos_] == '?') {
            ++pos_;
            double t_val = 0.0;
            if (!parse_ternary(t_val, err)) return false;
            skip_ws();
            if (pos_ >= src_.size() || src_[pos_] != ':') {
                err = "expected ':' in ternary expression";
                return false;
            }
            ++pos_;
            double f_val = 0.0;
            if (!parse_ternary(f_val, err)) return false;
            out = (out != 0.0) ? t_val : f_val;
        }
        return true;
    }

    bool parse_or(double& out, std::string& err) {
        if (!parse_and(out, err)) return false;
        for (;;) {
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == '|') {
                pos_ += (pos_ + 1u < src_.size() && src_[pos_ + 1u] == '|') ? 2u : 1u;
                double rhs = 0.0;
                if (!parse_and(rhs, err)) return false;
                out = ((out != 0.0) || (rhs != 0.0)) ? 1.0 : 0.0;
            } else {
                break;
            }
        }
        return true;
    }

    bool parse_and(double& out, std::string& err) {
        if (!parse_cmp(out, err)) return false;
        for (;;) {
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == '&') {
                pos_ += (pos_ + 1u < src_.size() && src_[pos_ + 1u] == '&') ? 2u : 1u;
                double rhs = 0.0;
                if (!parse_cmp(rhs, err)) return false;
                out = ((out != 0.0) && (rhs != 0.0)) ? 1.0 : 0.0;
            } else {
                break;
            }
        }
        return true;
    }

    bool parse_cmp(double& out, std::string& err) {
        if (!parse_add(out, err)) return false;
        for (;;) {
            skip_ws();
            if (pos_ + 1u < src_.size() && src_[pos_] == '=' && src_[pos_ + 1u] == '=') {
                pos_ += 2u;
                double rhs = 0.0;
                if (!parse_add(rhs, err)) return false;
                out = (out == rhs) ? 1.0 : 0.0;
            } else if (pos_ < src_.size() && src_[pos_] == '=' &&
                       (pos_ + 1u >= src_.size() || src_[pos_ + 1u] != '=')) {
                ++pos_;
                double rhs = 0.0;
                if (!parse_add(rhs, err)) return false;
                out = (out == rhs) ? 1.0 : 0.0;
            } else if (pos_ + 1u < src_.size() && src_[pos_] == '!' && src_[pos_ + 1u] == '=') {
                pos_ += 2u;
                double rhs = 0.0;
                if (!parse_add(rhs, err)) return false;
                out = (out != rhs) ? 1.0 : 0.0;
            } else if (pos_ + 1u < src_.size() && src_[pos_] == '<' && src_[pos_ + 1u] == '=') {
                pos_ += 2u;
                double rhs = 0.0;
                if (!parse_add(rhs, err)) return false;
                out = (out <= rhs) ? 1.0 : 0.0;
            } else if (pos_ + 1u < src_.size() && src_[pos_] == '>' && src_[pos_ + 1u] == '=') {
                pos_ += 2u;
                double rhs = 0.0;
                if (!parse_add(rhs, err)) return false;
                out = (out >= rhs) ? 1.0 : 0.0;
            } else if (pos_ < src_.size() && src_[pos_] == '<') {
                ++pos_;
                double rhs = 0.0;
                if (!parse_add(rhs, err)) return false;
                out = (out < rhs) ? 1.0 : 0.0;
            } else if (pos_ < src_.size() && src_[pos_] == '>') {
                ++pos_;
                double rhs = 0.0;
                if (!parse_add(rhs, err)) return false;
                out = (out > rhs) ? 1.0 : 0.0;
            } else {
                break;
            }
        }
        return true;
    }

    bool parse_add(double& out, std::string& err) {
        if (!parse_mul(out, err)) return false;
        for (;;) {
            skip_ws();
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) {
                const char op = src_[pos_++];
                double rhs = 0.0;
                if (!parse_mul(rhs, err)) return false;
                out = (op == '+') ? (out + rhs) : (out - rhs);
            } else {
                break;
            }
        }
        return true;
    }

    bool parse_mul(double& out, std::string& err) {
        if (!parse_unary(out, err)) return false;
        for (;;) {
            skip_ws();
            if (pos_ < src_.size() && (src_[pos_] == '*' || src_[pos_] == '/')) {
                if (src_[pos_] == '*' && pos_ + 1u < src_.size() && src_[pos_ + 1u] == '*') {
                    break; /* Handle ** in pow. */
                }
                const char op = src_[pos_++];
                double rhs = 0.0;
                if (!parse_unary(rhs, err)) return false;
                if (op == '/') {
                    if (rhs == 0.0) {
                        err = "division by zero in parameter expression";
                        return false;
                    }
                    out /= rhs;
                } else {
                    out *= rhs;
                }
            } else {
                break;
            }
        }
        return true;
    }

    bool parse_unary(double& out, std::string& err) {
        skip_ws();
        if (pos_ < src_.size() && src_[pos_] == '+') {
            ++pos_;
            return parse_unary(out, err);
        }
        if (pos_ < src_.size() && src_[pos_] == '-') {
            ++pos_;
            if (!parse_unary(out, err)) return false;
            out = -out;
            return true;
        }
        if (pos_ < src_.size() && src_[pos_] == '!') {
            ++pos_;
            if (!parse_unary(out, err)) return false;
            out = (out == 0.0) ? 1.0 : 0.0;
            return true;
        }
        return parse_pow(out, err);
    }

    bool parse_pow(double& out, std::string& err) {
        if (!parse_primary(out, err)) return false;
        skip_ws();
        if (pos_ < src_.size() && (src_[pos_] == '^' ||
                                   (src_[pos_] == '*' && pos_ + 1u < src_.size() && src_[pos_ + 1u] == '*'))) {
            pos_ += (src_[pos_] == '^') ? 1u : 2u;
            double exp_v = 0.0;
            if (!parse_unary(exp_v, err)) return false;
            out = std::pow(out, exp_v);
            if (!std::isfinite(out)) {
                err = "invalid power operation in parameter expression";
                return false;
            }
        }
        return true;
    }

    bool parse_primary(double& out, std::string& err) {
        skip_ws();
        if (pos_ >= src_.size()) {
            err = "unexpected end of parameter expression";
            return false;
        }
        if (src_[pos_] == '(') {
            ++pos_;
            if (!parse_ternary(out, err)) return false;
            skip_ws();
            if (pos_ >= src_.size() || src_[pos_] != ')') {
                err = "missing closing ')' in parameter expression";
                return false;
            }
            ++pos_;
            return true;
        }
        if (std::isdigit(static_cast<unsigned char>(src_[pos_])) || src_[pos_] == '.') {
            if (!parse_spice_number_prefix(src_, pos_, out)) {
                err = "invalid numeric literal or suffix in parameter expression";
                return false;
            }
            return true;
        }
        if (std::isalpha(static_cast<unsigned char>(src_[pos_])) || src_[pos_] == '_') {
            const std::size_t start = pos_;
            while (pos_ < src_.size() &&
                   (std::isalnum(static_cast<unsigned char>(src_[pos_])) || src_[pos_] == '_')) {
                ++pos_;
            }
            const std::string ident = to_lower(src_.substr(start, pos_ - start));
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == '(') {
                ++pos_;
                std::vector<double> args;
                skip_ws();
                if (pos_ < src_.size() && src_[pos_] != ')') {
                    for (;;) {
                        double a = 0.0;
                        if (!parse_ternary(a, err)) return false;
                        args.push_back(a);
                        skip_ws();
                        if (pos_ < src_.size() && src_[pos_] == ',') {
                            ++pos_;
                            continue;
                        }
                        break;
                    }
                }
                if (pos_ >= src_.size() || src_[pos_] != ')') {
                    err = "missing ')' after function '" + ident + "'";
                    return false;
                }
                ++pos_;
                return eval_func(ident, args, out, err);
            }
            if (ident == "pi") {
                out = std::numbers::pi;
                return true;
            }
            if (ident == "e") {
                out = std::numbers::e;
                return true;
            }
            const auto it = params_.find(ident);
            if (it == params_.end()) {
                if (ident == "vt") {
                    double temp_c = 27.0;
                    if (const auto tit = params_.find("temp"); tit != params_.end()) {
                        temp_c = tit->second;
                    }
                    constexpr double kBoltz = 1.380649e-23;
                    constexpr double kElemQ = 1.602176634e-19;
                    out = kBoltz * (temp_c + 273.15) / kElemQ;
                    return true;
                }
                if (ident == "temp") {
                    out = 27.0;
                    return true;
                }
                if (ident == "gmin") {
                    out = 1.0e-12;
                    return true;
                }
                if (ident == "true") {
                    out = 1.0;
                    return true;
                }
                if (ident == "false") {
                    out = 0.0;
                    return true;
                }
                err = "unresolved parameter '" + ident + "'";
                return false;
            }
            out = it->second;
            return true;
        }
        err = std::string("unexpected character '") + src_[pos_] + "' in parameter expression";
        return false;
    }

    bool eval_func(const std::string& fn, const std::vector<double>& a, double& out, std::string& err) const {
        if ((fn == "table" || fn == "pwl") && a.size() >= 3u && (a.size() % 2u == 1u)) {
            const double x = a[0];
            std::vector<std::pair<double, double>> pts;
            pts.reserve((a.size() - 1u) / 2u);
            for (std::size_t i = 1u; i + 1u < a.size(); i += 2u) {
                pts.emplace_back(a[i], a[i + 1u]);
            }
            std::sort(pts.begin(), pts.end(), [](const auto& lhs, const auto& rhs) {
                return lhs.first < rhs.first;
            });
            if (x <= pts.front().first) { out = pts.front().second; return true; }
            if (x >= pts.back().first) { out = pts.back().second; return true; }
            for (std::size_t i = 1u; i < pts.size(); ++i) {
                if (x <= pts[i].first) {
                    const double dx = pts[i].first - pts[i - 1u].first;
                    if (dx <= 0.0) { out = pts[i].second; return true; }
                    const double frac = (x - pts[i - 1u].first) / dx;
                    out = pts[i - 1u].second + frac * (pts[i].second - pts[i - 1u].second);
                    return true;
                }
            }
            out = pts.back().second;
            return true;
        }
        if (a.size() == 1u) {
            if (fn == "sin") { out = std::sin(a[0]); return true; }
            if (fn == "cos") { out = std::cos(a[0]); return true; }
            if (fn == "tan") { out = std::tan(a[0]); return true; }
            if (fn == "sinh") { out = std::sinh(a[0]); return true; }
            if (fn == "cosh") { out = std::cosh(a[0]); return true; }
            if (fn == "tanh") { out = std::tanh(a[0]); return true; }
            if (fn == "asinh") { out = std::asinh(a[0]); return true; }
            if (fn == "acosh") {
                if (a[0] < 1.0) { err = "acosh domain error"; return false; }
                out = std::acosh(a[0]);
                return true;
            }
            if (fn == "atanh") {
                if (std::abs(a[0]) >= 1.0) { err = "atanh domain error"; return false; }
                out = std::atanh(a[0]);
                return true;
            }
            if (fn == "asin") {
                if (a[0] < -1.0 || a[0] > 1.0) { err = "asin domain error"; return false; }
                out = std::asin(a[0]);
                return true;
            }
            if (fn == "acos") {
                if (a[0] < -1.0 || a[0] > 1.0) { err = "acos domain error"; return false; }
                out = std::acos(a[0]);
                return true;
            }
            if (fn == "atan" || fn == "arctan") { out = std::atan(a[0]); return true; }
            if (fn == "exp") { out = std::exp(a[0]); return true; }
            if (fn == "log" || fn == "ln") {
                if (a[0] <= 0.0) { err = "log domain error"; return false; }
                out = std::log(a[0]);
                return true;
            }
            if (fn == "log10") {
                if (a[0] <= 0.0) { err = "log10 domain error"; return false; }
                out = std::log10(a[0]);
                return true;
            }
            if (fn == "db") {
                out = 20.0 * std::log10(std::max(1.0e-30, std::abs(a[0])));
                return true;
            }
            if (fn == "flat") {
                /* LTspice uniform [-x, x] distribution: nominal deterministic center is 0.0. */
                out = 0.0;
                return true;
            }
            if (fn == "sqrt") {
                if (a[0] < 0.0) { err = "sqrt domain error"; return false; }
                out = std::sqrt(a[0]);
                return true;
            }
            if (fn == "sqr") { out = a[0] * a[0]; return true; }
            if (fn == "abs") { out = std::abs(a[0]); return true; }
            if (fn == "sgn") { out = (a[0] > 0.0) ? 1.0 : ((a[0] < 0.0) ? -1.0 : 0.0); return true; }
            if (fn == "u" || fn == "stp") { out = (a[0] > 0.0) ? 1.0 : ((a[0] < 0.0) ? 0.0 : 0.5); return true; }
            if (fn == "u2") { out = std::clamp(a[0], 0.0, 1.0); return true; }
            if (fn == "uramp") { out = (a[0] > 0.0) ? a[0] : 0.0; return true; }
            if (fn == "eq0") { out = (a[0] == 0.0) ? 1.0 : 0.0; return true; }
            if (fn == "ne0") { out = (a[0] != 0.0) ? 1.0 : 0.0; return true; }
            if (fn == "gt0") { out = (a[0] > 0.0) ? 1.0 : 0.0; return true; }
            if (fn == "ge0") { out = (a[0] >= 0.0) ? 1.0 : 0.0; return true; }
            if (fn == "lt0") { out = (a[0] < 0.0) ? 1.0 : 0.0; return true; }
            if (fn == "le0") { out = (a[0] <= 0.0) ? 1.0 : 0.0; return true; }
            if (fn == "floor") { out = std::floor(a[0]); return true; }
            if (fn == "ceil") { out = std::ceil(a[0]); return true; }
            if (fn == "round") { out = std::round(a[0]); return true; }
            if (fn == "nint") {
                const double f = std::floor(a[0]);
                const double frac = a[0] - f;
                if (frac < 0.5) out = f;
                else if (frac > 0.5) out = f + 1.0;
                else out = (std::fmod(f, 2.0) == 0.0) ? f : (f + 1.0);
                return true;
            }
            if (fn == "int") { out = std::trunc(a[0]); return true; }
            if (fn == "min" || fn == "max") { out = a[0]; return true; }
        } else if (a.size() == 2u) {
            if (fn == "pow") { out = std::pow(a[0], a[1]); return std::isfinite(out); }
            if (fn == "pwr") { out = std::pow(std::abs(a[0]), a[1]); return std::isfinite(out); }
            if (fn == "pwrs") {
                const double s = (a[0] < 0.0) ? -1.0 : 1.0;
                out = s * std::pow(std::abs(a[0]), a[1]);
                return std::isfinite(out);
            }
            if (fn == "min") { out = std::min(a[0], a[1]); return true; }
            if (fn == "max") { out = std::max(a[0], a[1]); return true; }
            if (fn == "atan2") { out = std::atan2(a[0], a[1]); return true; }
            if (fn == "hypot") { out = std::hypot(a[0], a[1]); return true; }
            /* Foundry PDK & LTspice statistical helpers: nominal deterministic center is a[0]. */
            if (fn == "agauss" || fn == "gauss" || fn == "unif" || fn == "aunif" ||
                fn == "mc" || fn == "wc") {
                out = a[0];
                return true;
            }
        } else if (a.size() == 3u) {
            if (fn == "if" || fn == "ternary_fcn") { out = (a[0] != 0.0) ? a[1] : a[2]; return true; }
            if (fn == "limit" || fn == "clamp") {
                const double lo = std::min(a[1], a[2]);
                const double hi = std::max(a[1], a[2]);
                out = std::clamp(a[0], lo, hi);
                return true;
            }
            /* Standard 3-argument foundry PDK statistical functions: agauss(nom, abs_var, sigma),
             * gauss(nom, rel_var, sigma), unif(nom, rel_var, ...), aunif(nom, abs_var, ...). */
            if (fn == "agauss" || fn == "gauss" || fn == "unif" || fn == "aunif") {
                out = a[0];
                return true;
            }
        }
        /* Check user-defined .FUNC definitions. */
        if (g_active_user_funcs != nullptr) {
            if (const auto fit = g_active_user_funcs->find(fn); fit != g_active_user_funcs->end()) {
                const auto& ufn = fit->second;
                if (a.size() != ufn.params.size()) {
                    err = ".FUNC '" + fn + "' expects " + std::to_string(ufn.params.size()) +
                          " arguments, got " + std::to_string(a.size());
                    return false;
                }
                if (depth_ >= kMaxFuncDepth) {
                    err = ".FUNC '" + fn + "' exceeded maximum recursion depth (" + std::to_string(kMaxFuncDepth) + ")";
                    return false;
                }
                ParamMap bound = params_;
                for (std::size_t i = 0; i < ufn.params.size(); ++i) {
                    bound[ufn.params[i]] = a[i];
                }
                ParamExprParser sub(ufn.body, bound, depth_ + 1);
                return sub.parse(out, err);
            }
        }
        err = "unknown or wrong-arity function '" + fn + "' in parameter expression";
        return false;
    }

    std::string_view src_;
    const ParamMap& params_;
    int depth_{0};
    std::size_t pos_{0};
};

Diagnostic eval_value(
    std::size_t line_no,
    const std::string& token,
    const ParamMap& params,
    double& out_val) {
    std::string_view sv(token);
    while (sv.size() >= 2u &&
           ((sv.front() == '{' && sv.back() == '}') ||
            (sv.front() == '\'' && sv.back() == '\''))) {
        sv = sv.substr(1u, sv.size() - 2u);
    }
    ParamExprParser p(sv, params);
    std::string err;
    if (!p.parse(out_val, err)) {
        return line_err(line_no, StatusCode::InvalidArgument, err + " in '" + token + "'");
    }
    return Diagnostic::success();
}

struct LtraModelParams {
    double r_per_m{0.0};
    double l_per_m{0.0};
    double g_per_m{0.0};
    double c_per_m{0.0};
    double length_m{1.0};
    std::size_t nsegs{16};
};

struct CplModelParams {
    double r_per_m{0.0};
    double rm_per_m{0.0};
    double l_per_m{0.0};
    double lm_per_m{0.0};
    double g_per_m{0.0};
    double gm_per_m{0.0};
    double c_per_m{0.0};
    double cm_per_m{0.0};
    double length_m{1.0};
    std::size_t nsegs{16};
    bool nsegs_explicit{false};
    std::size_t n_lines{2};
    std::vector<double> r_mat;
    std::vector<double> l_mat;
    std::vector<double> g_mat;
    std::vector<double> c_mat;
};

struct PassiveModelParams {
    double tc1{0.0};
    double tc2{0.0};
    double tce{0.0};
    bool has_tce{false};
    double tnom_c{27.0};
    double rsh{0.0};
    double resistivity{0.0};
    double defw{10e-6};
    double narrow{0.0};
    double cj{0.0};    /* Area capacitance (F/m^2) for .MODEL C */
    double cjsw{0.0};  /* Perimeter capacitance (F/m) for .MODEL C */
    std::optional<double> default_value;
};

/* BSIM3v3 / BSIM4 L/W/P binning coefficients: P_eff = P0 + L_p/Ls + W_p/Ws + P_p/(Ls*Ws),
 * where Ls = (binunit == 1 ? L_m*1e6 : L_m), Ws = (binunit == 1 ? W_m*1e6 : W_m). */
struct MosfetBinDeltas {
    int binunit{1};
    double l_vth0{0.0}, w_vth0{0.0}, p_vth0{0.0};
    double l_u0{0.0}, w_u0{0.0}, p_u0{0.0};
    double l_k1{0.0}, w_k1{0.0}, p_k1{0.0};
    double l_k2{0.0}, w_k2{0.0}, p_k2{0.0};
    double l_vsat{0.0}, w_vsat{0.0}, p_vsat{0.0};
    double l_rdsw{0.0}, w_rdsw{0.0}, p_rdsw{0.0};
    double l_pclm{0.0}, w_pclm{0.0}, p_pclm{0.0};
    double l_eta0{0.0}, w_eta0{0.0}, p_eta0{0.0};
    double l_voff{0.0}, w_voff{0.0}, p_voff{0.0};
    double l_nfactor{0.0}, w_nfactor{0.0}, p_nfactor{0.0};
    double l_ua{0.0}, w_ua{0.0}, p_ua{0.0};
    double l_ub{0.0}, w_ub{0.0}, p_ub{0.0};
    double l_uc{0.0}, w_uc{0.0}, p_uc{0.0};
};

struct UrcModelParams {
    double k{1.5};
    double fmax_hz{1.0e9};
    double rperl{1000.0};
    double cperl{1.0e-12};
    double isperl{0.0};
    double rsperl{0.0};
};

struct XspiceModelParams {
    std::string model_type;
    bool is_analog{false};
    core::XspiceAnalogKind analog_kind{core::XspiceAnalogKind::Potentiometer};
    double rise_delay_s{1.0e-9};
    double fall_delay_s{1.0e-9};
    double input_load_f{0.0};
    double in_low_v{0.8};
    double in_high_v{2.0};
    double out_low_v{0.0};
    double out_high_v{3.3};
    double out_undef_v{1.65};
    double t_rise_s{1.0e-9};
    double t_fall_s{1.0e-9};
    std::unordered_map<std::string, double> num_params;
    std::unordered_map<std::string, bool> bool_params;
    std::unordered_map<std::string, std::string> str_params;
    std::unordered_map<std::string, std::vector<double>> arr_params;
};

struct XyceDigParams {
    double delay_s{1.0e-9};
    double s0tsw_s{1.0e-9};
    double s1tsw_s{1.0e-9};
    double rload_ohms{0.0};
    double cload_f{0.0};
    double clo_f{0.0};
    double chi_f{0.0};
    double vref_v{0.0};
};

struct TranslineModelParams {
    double r_per_m{0.0};
    double l_per_m{0.0};
    double g_per_m{0.0};
    double c_per_m{0.0};
    double length_m{1.0};
    std::size_t lumps{10u};
};

struct YlinModelParams {
    std::size_t n_ports{0u};
    double z0_ohms{50.0};
    std::vector<double> dc_y; /* row-major n_ports x n_ports real DC admittance */
};

struct ModelDef {
    enum class Kind {
        Diode, Switch, CurrentSwitch, Mosfet, Vdmos, Bjt, Jfet, Igbt, Thyristor, Mesfet, Core, Osdi, Ltra, Cpl, Urc,
        Transline, Lin, Resistor, Capacitor, Inductor, Xspice, XyceDig
    };
    Kind kind{Kind::Diode};
    core::DiodeSpec diode_template{};
    core::SwitchSpec switch_template{};
    core::CurrentSwitchSpec cswitch_template{};
    core::MosfetSpec mosfet_template{};
    double mosfet_js_density{0.0}; /* A/m^2 saturation current density (JS/JSS/JSD) */
    MosfetBinDeltas mosfet_bin_deltas{};
    core::VdmosSpec vdmos_template{};
    core::BjtSpec bjt_template{};
    core::JfetSpec jfet_template{};
    core::IgbtSpec igbt_template{};
    core::ThyristorSpec thyristor_template{};
    core::MesfetSpec mesfet_template{};
    core::SaturableCoreSpec core_template{};
    LtraModelParams ltra_params{};
    CplModelParams cpl_params{};
    UrcModelParams urc_params{};
    TranslineModelParams transline_params{};
    YlinModelParams lin_params{};
    PassiveModelParams passive_params{};
    XspiceModelParams xspice_params{};
    XyceDigParams xyce_dig_params{};
    std::string osdi_library_path;
    std::string osdi_model_name;
    std::vector<std::pair<std::string, double>> osdi_model_params;
    std::vector<std::string> osdi_candidate_libs;
    /* Geometry binning window (SKY130 / GF180MCU .MODEL name.0 ... lmin= lmax= wmin= wmax=). */
    double lmin_m{0.0};
    double lmax_m{1.0e9};
    double wmin_m{0.0};
    double wmax_m{1.0e9};
    bool has_bin_bounds{false};
    bool vdmos_is_level18{false};
};

using PortMap = std::unordered_map<std::string, std::string>;

struct SubcktDef {
    std::string name;
    std::vector<std::string> ports;
    std::vector<std::pair<std::string, std::string>> optional_ports;
    std::vector<std::pair<std::string, std::string>> default_params;
    std::vector<LogicalLine> body;
    std::string base_dir;
};

struct ElaboratorState {
    Circuit circuit;
    std::vector<AnalysisCommand> analyses;
    std::vector<MeasCommand> measurements;
    std::vector<StepSpec> steps;
    std::vector<DataTableSpec> data_tables;
    std::string active_data_table;
    std::vector<SpPortDecl> declared_ports; /* RF P-elements registered for implicit .SP */
    std::size_t connect_counter{0};
    DeckOptions options;
    SpefSummary spef_summary;
    ParamMap global_params;
    UserFuncMap user_funcs;
    std::unordered_set<std::string> global_nodes;
    std::unordered_map<std::string, ModelDef> models;
    /* Raw (type_low, kv_tokens) per .MODEL name to support chained AKO:<base> model inheritance. */
    std::unordered_map<std::string, std::pair<std::string, std::vector<std::string>>> model_raw_sources;
    /* Geometry-binned models keyed by base name (e.g. "sky130_fd_pr__nfet_01v8__model" for .0/.1/...). */
    std::unordered_map<std::string, std::vector<ModelDef>> binned_models;
    std::unordered_map<std::string, SubcktDef> subckts;
    std::vector<std::string> registered_osdi_libs;
    /* Map lower-case module name -> (resolved file path, original module name) from .VA / .HDL directives. */
    std::unordered_map<std::string, std::pair<std::string, std::string>> vams_modules;
    std::vector<std::string> pending_spef_files;
    ParseOptions parse_opts;
    std::vector<std::string> subckt_stack;
    std::vector<std::string> include_stack;
    std::unordered_set<std::uint32_t> real_summing_nodes;
    std::vector<LogicalLine> raw_control_script_lines;

    /* Resolve a relative .OSDI / pre_osdi library path against base_dir when applicable. */
    std::string resolve_osdi_path(const std::string& raw_path) const {
        if (raw_path.empty()) return raw_path;
        std::filesystem::path p(raw_path);
        if (p.is_absolute() || parse_opts.base_dir.empty()) return raw_path;
        std::error_code ec;
        if (std::filesystem::exists(p, ec)) return raw_path;
        const std::filesystem::path joined = std::filesystem::path(parse_opts.base_dir) / p;
        if (std::filesystem::exists(joined, ec)) return joined.string();
        return raw_path;
    }

    /* Register a .MODEL card, also indexing under its base name if it uses numeric bin suffix `.0`, `.1`, etc. */
    void register_model(const std::string& model_name, ModelDef def) {
        const std::size_t dot = model_name.rfind('.');
        bool has_numeric_bin = false;
        if (dot != std::string::npos && dot > 0u && dot + 1u < model_name.size()) {
            has_numeric_bin = true;
            for (std::size_t i = dot + 1u; i < model_name.size(); ++i) {
                if (!std::isdigit(static_cast<unsigned char>(model_name[i]))) {
                    has_numeric_bin = false;
                    break;
                }
            }
        }
        if (has_numeric_bin) {
            const std::string base = model_name.substr(0, dot);
            binned_models[base].push_back(def);
        }
        models[model_name] = std::move(def);
    }

    /* Resolve exact model or select the matching L/W geometry bin from binned_models. */
    const ModelDef* resolve_model(const std::string& mname, double eff_l_m = 0.0, double eff_w_m = 0.0) const {
        if (const auto it = models.find(mname); it != models.end()) {
            return &it->second;
        }
        const auto bit = binned_models.find(mname);
        if (bit == binned_models.end() || bit->second.empty()) return nullptr;
        const auto& bins = bit->second;
        /* 1. Exact containment match (with tiny relative tolerance on bin boundaries). */
        for (const auto& b : bins) {
            const double eps_l = std::max(1.0e-12, 1.0e-6 * b.lmin_m);
            const double eps_w = std::max(1.0e-12, 1.0e-6 * b.wmin_m);
            if (eff_l_m >= b.lmin_m - eps_l && eff_l_m <= b.lmax_m + eps_l &&
                eff_w_m >= b.wmin_m - eps_w && eff_w_m <= b.wmax_m + eps_w) {
                return &b;
            }
        }
        /* 2. Nearest-window fallback in log-space when geometry sits just outside bin range. */
        const ModelDef* best = &bins.front();
        double best_dist = std::numeric_limits<double>::infinity();
        for (const auto& b : bins) {
            const double dl = (eff_l_m < b.lmin_m) ? (b.lmin_m - eff_l_m)
                            : ((eff_l_m > b.lmax_m) ? (eff_l_m - b.lmax_m) : 0.0);
            const double dw = (eff_w_m < b.wmin_m) ? (b.wmin_m - eff_w_m)
                            : ((eff_w_m > b.wmax_m) ? (eff_w_m - b.wmax_m) : 0.0);
            const double dist = dl / std::max(eff_l_m, 1.0e-9) + dw / std::max(eff_w_m, 1.0e-9);
            if (dist < best_dist) {
                best_dist = dist;
                best = &b;
            }
        }
        return best;
    }

    std::string resolve_node_name(
        const std::string& raw_node,
        const std::string& scope_prefix,
        const PortMap& port_map) const {
        const std::string low = to_lower(raw_node);
        if (low == "0" || low == "gnd") return "0";
        if (global_nodes.find(low) != global_nodes.end()) {
            return low;
        }
        if (!port_map.empty()) {
            const auto it = port_map.find(low);
            if (it != port_map.end()) return it->second;
        }
        return scope_prefix.empty() ? low : (to_lower(scope_prefix) + "." + low);
    }

    NodeId resolve_node(
        const std::string& raw_node,
        const std::string& scope_prefix,
        const PortMap& port_map) {
        const std::string resolved = resolve_node_name(raw_node, scope_prefix, port_map);
        if (resolved == "0") return NodeId{0};
        return circuit.get_or_add_node(resolved);
    }

    static std::string scoped_id(const std::string& raw_id, const std::string& scope_prefix) {
        return scope_prefix.empty() ? raw_id : (scope_prefix + "." + raw_id);
    }

    /* Expand user-defined .FUNC calls inside behavioral expressions (bounded recursion depth 8). */
    std::string expand_user_funcs_in_expr(const std::string& expr, int depth = 0) const {
        if (user_funcs.empty() || depth >= 8) return expr;
        std::string out;
        out.reserve(expr.size() + 32u);
        std::size_t i = 0;
        const std::size_t n = expr.size();
        while (i < n) {
            const bool prev_is_ident_or_num =
                (i > 0u) && (std::isalnum(static_cast<unsigned char>(expr[i - 1u])) ||
                             expr[i - 1u] == '_' || expr[i - 1u] == '.');
            if (!prev_is_ident_or_num && (std::isalpha(static_cast<unsigned char>(expr[i])) || expr[i] == '_')) {
                std::size_t j = i + 1u;
                while (j < n && (std::isalnum(static_cast<unsigned char>(expr[j])) || expr[j] == '_')) ++j;
                std::size_t k = j;
                while (k < n && std::isspace(static_cast<unsigned char>(expr[k]))) ++k;
                const std::string ident = expr.substr(i, j - i);
                const std::string low = to_lower(ident);
                if (k < n && expr[k] == '(') {
                    const auto fit = user_funcs.find(low);
                    if (fit != user_funcs.end()) {
                        int pdepth = 0;
                        std::vector<std::string> call_args;
                        std::size_t arg_start = k + 1u;
                        std::size_t close = std::string::npos;
                        for (std::size_t p = k; p < n; ++p) {
                            if (expr[p] == '(') ++pdepth;
                            else if (expr[p] == ')') {
                                --pdepth;
                                if (pdepth == 0) {
                                    const std::string last = trim(expr.substr(arg_start, p - arg_start));
                                    if (!last.empty() || !call_args.empty()) call_args.push_back(last);
                                    close = p;
                                    break;
                                }
                            } else if (expr[p] == ',' && pdepth == 1) {
                                call_args.push_back(trim(expr.substr(arg_start, p - arg_start)));
                                arg_start = p + 1u;
                            }
                        }
                        if (close != std::string::npos && call_args.size() == fit->second.params.size()) {
                            std::unordered_map<std::string, std::string> arg_subst;
                            for (std::size_t a = 0; a < call_args.size(); ++a) {
                                arg_subst[fit->second.params[a]] = "(" + expand_user_funcs_in_expr(call_args[a], depth + 1) + ")";
                            }
                            const std::string& body = fit->second.body;
                            std::string expanded;
                            expanded.reserve(body.size() + 32u);
                            std::size_t b = 0;
                            while (b < body.size()) {
                                const bool bprev =
                                    (b > 0u) && (std::isalnum(static_cast<unsigned char>(body[b - 1u])) ||
                                                 body[b - 1u] == '_' || body[b - 1u] == '.');
                                if (!bprev && (std::isalpha(static_cast<unsigned char>(body[b])) || body[b] == '_')) {
                                    std::size_t bj = b + 1u;
                                    while (bj < body.size() && (std::isalnum(static_cast<unsigned char>(body[bj])) || body[bj] == '_')) ++bj;
                                    std::size_t bk = bj;
                                    while (bk < body.size() && std::isspace(static_cast<unsigned char>(body[bk]))) ++bk;
                                    const std::string bident = body.substr(b, bj - b);
                                    const std::string blow = to_lower(bident);
                                    if ((blow == "v" || blow == "i") && bk < body.size() && body[bk] == '(') {
                                        /* Preserve v(node)/v(a,b)/i(src) port references verbatim without substituting param names. */
                                        int vpdepth = 0;
                                        std::size_t endp = bk;
                                        for (; endp < body.size(); ++endp) {
                                            if (body[endp] == '(') ++vpdepth;
                                            else if (body[endp] == ')') {
                                                --vpdepth;
                                                if (vpdepth == 0) {
                                                    ++endp;
                                                    break;
                                                }
                                            }
                                        }
                                        expanded += body.substr(b, endp - b);
                                        b = endp;
                                        continue;
                                    }
                                    if (!(bk < body.size() && body[bk] == '(')) {
                                        if (const auto ait = arg_subst.find(blow); ait != arg_subst.end()) {
                                            expanded += ait->second;
                                            b = bj;
                                            continue;
                                        }
                                    }
                                    expanded += bident;
                                    b = bj;
                                    continue;
                                }
                                expanded.push_back(body[b++]);
                            }
                            out += "(" + expand_user_funcs_in_expr(expanded, depth + 1) + ")";
                            i = close + 1u;
                            continue;
                        }
                    }
                }
                out += ident;
                i = j;
                continue;
            }
            out.push_back(expr[i++]);
        }
        return out;
    }

    /* Rewrite v(node), v(a,b), i(src) for subcircuit scope AND substitute .PARAM / .FUNC symbols. */
    std::string rewrite_behavioral_expr(
        const std::string& raw_expr,
        const std::string& scope_prefix,
        const PortMap& port_map,
        const ParamMap* params = nullptr) {
        const std::string expr = expand_user_funcs_in_expr(raw_expr);
        std::string out;
        out.reserve(expr.size() + 32u);
        std::size_t i = 0;
        const std::size_t n = expr.size();
        bool in_squote = false;
        while (i < n) {
            const bool prev_is_ident_or_num =
                (i > 0u) && (std::isalnum(static_cast<unsigned char>(expr[i - 1u])) ||
                             expr[i - 1u] == '_' || expr[i - 1u] == '.');
            if ((expr[i] == 'v' || expr[i] == 'V' || expr[i] == 'i' || expr[i] == 'I') && !prev_is_ident_or_num) {
                std::size_t j = i + 1u;
                while (j < n && std::isspace(static_cast<unsigned char>(expr[j]))) ++j;
                if (j < n && expr[j] == '(') {
                    const bool is_v = (expr[i] == 'v' || expr[i] == 'V');
                    std::size_t close = expr.find(')', j + 1u);
                    if (close != std::string::npos) {
                        const std::string inside = expr.substr(j + 1u, close - j - 1u);
                        out.push_back(expr[i]);
                        out.push_back('(');
                        if (is_v) {
                            const std::size_t comma = inside.find(',');
                            if (comma == std::string::npos) {
                                const NodeId nid = resolve_node(trim(inside), scope_prefix, port_map);
                                out += circuit.nodes[nid.value];
                            } else {
                                const NodeId n1 = resolve_node(trim(inside.substr(0, comma)), scope_prefix, port_map);
                                const NodeId n2 = resolve_node(trim(inside.substr(comma + 1u)), scope_prefix, port_map);
                                out += circuit.nodes[n1.value];
                                out.push_back(',');
                                out += circuit.nodes[n2.value];
                            }
                        } else {
                            out += scoped_id(trim(inside), scope_prefix);
                        }
                        out.push_back(')');
                        i = close + 1u;
                        continue;
                    }
                }
            }
            /* Substitute standalone .PARAM identifiers (not function calls, not numeric suffixes)
             * and inline table("file") / tablefile("file") calls sorted ascending by x. */
            if (!prev_is_ident_or_num && (std::isalpha(static_cast<unsigned char>(expr[i])) || expr[i] == '_')) {
                std::size_t j = i + 1u;
                while (j < n && (std::isalnum(static_cast<unsigned char>(expr[j])) || expr[j] == '_')) ++j;
                std::size_t k = j;
                while (k < n && std::isspace(static_cast<unsigned char>(expr[k]))) ++k;
                const bool is_call = (k < n && expr[k] == '(');
                const std::string ident = expr.substr(i, j - i);
                const std::string low = to_lower(ident);
                if (is_call && (low == "table" || low == "tablefile")) {
                    int pdepth = 0;
                    std::vector<std::string> call_args;
                    std::size_t astart = k + 1u;
                    std::size_t close = std::string::npos;
                    char qch = '\0';
                    for (std::size_t p = k; p < n; ++p) {
                        const char c = expr[p];
                        if (qch != '\0') {
                            if (c == qch) qch = '\0';
                            continue;
                        }
                        if (c == '"' || c == '\'') {
                            qch = c;
                            continue;
                        }
                        if (c == '(') ++pdepth;
                        else if (c == ')') {
                            --pdepth;
                            if (pdepth == 0) {
                                call_args.push_back(trim(expr.substr(astart, p - astart)));
                                close = p;
                                break;
                            }
                        } else if (c == ',' && pdepth == 1) {
                            call_args.push_back(trim(expr.substr(astart, p - astart)));
                            astart = p + 1u;
                        }
                    }
                    if (close != std::string::npos && (call_args.size() == 1u || call_args.size() == 2u)) {
                        const std::string& farg = call_args.back();
                        const bool is_quoted =
                            (farg.size() >= 2u &&
                             ((farg.front() == '"' && farg.back() == '"') ||
                              (farg.front() == '\'' && farg.back() == '\'')));
                        if (is_quoted) {
                            std::filesystem::path fp = unquote(farg);
                            if (fp.is_relative() && !parse_opts.base_dir.empty()) {
                                fp = std::filesystem::path(parse_opts.base_dir) / fp;
                            }
                            std::ifstream ifs(fp);
                            if (ifs) {
                                std::vector<std::pair<double, double>> pts;
                                ParamMap empty_p;
                                const ParamMap& pmap = (params != nullptr) ? *params : empty_p;
                                std::string ln;
                                while (std::getline(ifs, ln)) {
                                    const std::string tln = trim(ln);
                                    if (tln.empty() || tln[0] == '*' || tln[0] == '#' || tln[0] == ';') continue;
                                    const auto rtoks = tokenize_spice_line(tln);
                                    if (rtoks.size() < 2u) continue;
                                    double xv = 0.0, yv = 0.0;
                                    if (eval_value(0u, rtoks[0], pmap, xv).ok() &&
                                        eval_value(0u, rtoks[1], pmap, yv).ok()) {
                                        pts.emplace_back(xv, yv);
                                    }
                                }
                                if (!pts.empty()) {
                                    std::sort(pts.begin(), pts.end(),
                                              [](const auto& a, const auto& b) { return a.first < b.first; });
                                    const std::string x_expr =
                                        (call_args.size() == 2u && !call_args[0].empty())
                                            ? rewrite_behavioral_expr(call_args[0], scope_prefix, port_map, params)
                                            : std::string("time");
                                    std::ostringstream oss;
                                    oss.imbue(std::locale::classic());
                                    oss << std::setprecision(15) << "table(" << x_expr;
                                    for (const auto& [xv, yv] : pts) {
                                        oss << "," << xv << "," << yv;
                                    }
                                    oss << ")";
                                    out += oss.str();
                                    i = close + 1u;
                                    continue;
                                }
                            }
                        }
                    }
                }
                if (!is_call && low != "time" && low != "pi" && low != "e" && low != "temp" && low != "temper") {
                    if (params != nullptr) {
                        const auto pit = params->find(low);
                        if (pit != params->end()) {
                            std::ostringstream oss;
                            oss << std::setprecision(17) << "(" << pit->second << ")";
                            out += oss.str();
                            i = j;
                            continue;
                        }
                    }
                }
                out += ident;
                i = j;
                continue;
            }
            if (expr[i] == '{') {
                out.push_back('(');
                ++i;
            } else if (expr[i] == '}') {
                out.push_back(')');
                ++i;
            } else if (expr[i] == '\'') {
                out.push_back(in_squote ? ')' : '(');
                in_squote = !in_squote;
                ++i;
            } else {
                out.push_back(expr[i++]);
            }
        }
        return out;
    }
};

/* Parse key=value assignments from a slice of tokens. */
Diagnostic parse_param_assignments(
    std::size_t line_no,
    const std::vector<std::string>& tokens,
    std::size_t start_idx,
    ParamMap& params,
    const std::unordered_set<std::string>* locked_overrides = nullptr) {
    for (std::size_t i = start_idx; i < tokens.size(); ++i) {
        const std::string& tok = tokens[i];
        const std::size_t eq = tok.find('=');
        if (eq == std::string::npos || eq == 0u || eq + 1u >= tok.size()) {
            return line_err(line_no, StatusCode::InvalidArgument, "expected name=value in .PARAM, got '" + tok + "'");
        }
        const std::string key = to_lower(tok.substr(0, eq));
        std::string val_str = tok.substr(eq + 1u);
        while (i + 1u < tokens.size() && tokens[i + 1u].find('=') == std::string::npos) {
            val_str.push_back(' ');
            std::string part = tokens[++i];
            if (part.size() >= 2u && part.front() == '{' && part.back() == '}') {
                part = "(" + part.substr(1u, part.size() - 2u) + ")";
            }
            val_str += part;
        }
        double val = 0.0;
        if (auto d = eval_value(line_no, val_str, params, val); !d.ok()) return d;
        if (locked_overrides == nullptr || !locked_overrides->contains(key)) {
            params[key] = val;
        }
    }
    return Diagnostic::success();
}

/* Parse PULSE(...), SIN(...), PWL(...), EXP(...), SFFM(...), AM(...), or TRNOISE(...) waveform token(s). */
Diagnostic parse_waveform_spec(
    std::size_t line_no,
    const std::string& wf_kind_low,
    const std::vector<std::string>& args,
    const ParamMap& params,
    const std::string& base_dir,
    core::Waveform& out_wf) {
    if (wf_kind_low == "pwl") {
        core::PwlWaveform pwl{};
        double time_scale = 1.0;
        double value_scale = 1.0;
        std::string pwl_file;

        /* Flatten a list of tokens into (is_relative, time, value) points, expanding REPEAT blocks. */
        struct RawPt {
            bool rel{false};
            double t{0.0};
            double v{0.0};
        };
        auto parse_point_stream = [&](const std::vector<std::string>& toks, std::vector<RawPt>& out_pts) -> Diagnostic {
            std::vector<std::string> flat;
            for (const auto& tk : toks) {
                if (tk.size() >= 2u && tk.front() == '(' && tk.back() == ')') {
                    const auto inner = tokenize_spice_line(tk.substr(1u, tk.size() - 2u));
                    flat.insert(flat.end(), inner.begin(), inner.end());
                } else {
                    flat.push_back(tk);
                }
            }
            if (flat.size() % 2u != 0u) {
                return line_err(line_no, StatusCode::InvalidArgument, "PWL requires an even number of (time, value) pairs");
            }
            for (std::size_t k = 0; k < flat.size(); k += 2u) {
                const std::string& ttok = flat[k];
                const bool is_rel = (!ttok.empty() && ttok[0] == '+');
                double tv = 0.0;
                double vv = 0.0;
                if (auto d = eval_value(line_no, is_rel ? ttok.substr(1u) : ttok, params, tv); !d.ok()) return d;
                if (auto d = eval_value(line_no, flat[k + 1u], params, vv); !d.ok()) return d;
                out_pts.push_back(RawPt{is_rel, tv, vv});
            }
            return Diagnostic::success();
        };

        std::vector<RawPt> raw_pts;
        std::vector<std::string> pending_pair_toks;
        auto flush_pending = [&]() -> Diagnostic {
            if (pending_pair_toks.empty()) return Diagnostic::success();
            if (auto d = parse_point_stream(pending_pair_toks, raw_pts); !d.ok()) return d;
            pending_pair_toks.clear();
            return Diagnostic::success();
        };

        bool has_repeat_forever = false;
        std::size_t repeat_forever_start_idx = 0;

        for (std::size_t i = 0; i < args.size(); ++i) {
            const std::string& tok = args[i];
            const std::string low = to_lower(tok);
            const std::size_t eq = tok.find('=');
            if (eq != std::string::npos) {
                const std::string k = to_lower(tok.substr(0, eq));
                const std::string v = tok.substr(eq + 1u);
                if (k == "r") {
                    double rv = 0.0;
                    if (auto d = eval_value(line_no, v, params, rv); !d.ok()) return d;
                    pwl.repeat_from_s = rv;
                    continue;
                }
                if (k == "td") {
                    double td = 0.0;
                    if (auto d = eval_value(line_no, v, params, td); !d.ok()) return d;
                    pwl.delay_s = td;
                    continue;
                }
                if (k == "time_scale_factor" || k == "tsf") {
                    if (auto d = eval_value(line_no, v, params, time_scale); !d.ok()) return d;
                    continue;
                }
                if (k == "value_scale_factor" || k == "vsf") {
                    if (auto d = eval_value(line_no, v, params, value_scale); !d.ok()) return d;
                    continue;
                }
                if (k == "file") {
                    pwl_file = unquote(v);
                    continue;
                }
            }
            if (low == "file" && i + 1u < args.size()) {
                pwl_file = unquote(args[++i]);
                continue;
            }
            if (low == "r" && i + 1u < args.size()) {
                double rv = 0.0;
                if (auto d = eval_value(line_no, args[++i], params, rv); !d.ok()) return d;
                pwl.repeat_from_s = rv;
                continue;
            }
            if (low == "td" && i + 1u < args.size()) {
                double td = 0.0;
                if (auto d = eval_value(line_no, args[++i], params, td); !d.ok()) return d;
                pwl.delay_s = td;
                continue;
            }
            if (low == "repeat") {
                if (auto d = flush_pending(); !d.ok()) return d;
                bool forever = false;
                std::size_t repeat_count = 1;
                if (i + 1u < args.size() && to_lower(args[i + 1u]) == "forever") {
                    forever = true;
                    ++i;
                } else if (i + 2u < args.size() && to_lower(args[i + 1u]) == "for") {
                    double cnt = 0.0;
                    if (auto d = eval_value(line_no, args[i + 2u], params, cnt); !d.ok()) return d;
                    if (cnt < 1.0 || cnt > 10'000.0) {
                        return line_err(line_no, StatusCode::InvalidArgument, "PWL REPEAT FOR count must be in [1, 10000]");
                    }
                    repeat_count = static_cast<std::size_t>(std::llround(cnt));
                    i += 2u;
                } else {
                    return line_err(line_no, StatusCode::InvalidArgument, "PWL REPEAT requires 'FOR <N>' or 'FOREVER'");
                }
                std::vector<std::string> body_toks;
                ++i;
                while (i < args.size() && to_lower(args[i]) != "endrepeat") {
                    body_toks.push_back(args[i++]);
                }
                std::vector<RawPt> block_pts;
                if (auto d = parse_point_stream(body_toks, block_pts); !d.ok()) return d;
                if (block_pts.empty()) {
                    return line_err(line_no, StatusCode::InvalidArgument, "PWL REPEAT block cannot be empty");
                }
                if (forever) {
                    has_repeat_forever = true;
                    repeat_forever_start_idx = raw_pts.size();
                    raw_pts.insert(raw_pts.end(), block_pts.begin(), block_pts.end());
                } else {
                    for (std::size_t rep = 0; rep < repeat_count; ++rep) {
                        for (std::size_t b = 0; b < block_pts.size(); ++b) {
                            RawPt pt = block_pts[b];
                            if (rep > 0u && !pt.rel) {
                                /* Convert absolute repeat block times into relative deltas across cycles. */
                                const double prev_t = (b == 0u) ? 0.0 : block_pts[b - 1u].t;
                                pt.rel = true;
                                pt.t = (b == 0u) ? pt.t : (pt.t - prev_t);
                            }
                            if (raw_pts.size() >= 100'000u) {
                                return line_err(line_no, StatusCode::ResourceExhausted, "PWL exceeds 100,000 point limit");
                            }
                            raw_pts.push_back(pt);
                        }
                    }
                }
                continue;
            }
            if (low == "endrepeat") continue;
            pending_pair_toks.push_back(tok);
        }
        if (auto d = flush_pending(); !d.ok()) return d;

        if (!pwl_file.empty()) {
            std::filesystem::path fpath(pwl_file);
            if (fpath.is_relative() && !base_dir.empty()) {
                fpath = std::filesystem::path(base_dir) / fpath;
            }
            std::ifstream ifs(fpath);
            if (!ifs) {
                return line_err(line_no, StatusCode::InvalidArgument, "failed to open PWL FILE '" + fpath.string() + "'");
            }
            std::string fline;
            std::vector<std::string> file_toks;
            while (std::getline(ifs, fline)) {
                const std::string t = trim(fline);
                if (t.empty() || t[0] == '*' || t[0] == '#' || t[0] == ';') continue;
                const auto ftoks = tokenize_spice_line(t);
                file_toks.insert(file_toks.end(), ftoks.begin(), ftoks.end());
                if (file_toks.size() > 200'000u) {
                    return line_err(line_no, StatusCode::ResourceExhausted, "PWL FILE exceeds 100,000 point limit");
                }
            }
            if (auto d = parse_point_stream(file_toks, raw_pts); !d.ok()) return d;
        }

        if (raw_pts.empty()) {
            return line_err(line_no, StatusCode::InvalidArgument, "PWL requires an even number of (time, value) pairs");
        }
        double cur_t = 0.0;
        for (std::size_t idx = 0; idx < raw_pts.size(); ++idx) {
            const RawPt& rp = raw_pts[idx];
            const double scaled_t = rp.t * time_scale;
            const double abs_t = rp.rel ? (cur_t + scaled_t) : scaled_t;
            cur_t = abs_t;
            const double abs_v = rp.v * value_scale;
            if (has_repeat_forever && idx == repeat_forever_start_idx) {
                pwl.repeat_from_s = abs_t;
            }
            /* Avoid exact duplicate identical consecutive points generated at REPEAT boundaries. */
            if (!pwl.points.empty() &&
                std::abs(pwl.points.back().time_s - abs_t) <= 1.0e-18 &&
                std::abs(pwl.points.back().value - abs_v) <= 1.0e-18) {
                continue;
            }
            pwl.points.push_back(core::PwlPoint{abs_t, abs_v});
        }
        out_wf = std::move(pwl);
        return Diagnostic::success();
    }

    if (wf_kind_low == "pat") {
        /* PAT(v_hi v_lo td tr tf tbit b<bits> [r=<N>]) */
        if (args.size() < 7u) {
            return line_err(line_no, StatusCode::InvalidArgument,
                            "PAT requires v_hi v_lo td tr tf tbit <bits> [r=<N>]");
        }
        core::PatWaveform pat{};
        if (auto d = eval_value(line_no, args[0], params, pat.v_hi); !d.ok()) return d;
        if (auto d = eval_value(line_no, args[1], params, pat.v_lo); !d.ok()) return d;
        if (auto d = eval_value(line_no, args[2], params, pat.delay_s); !d.ok()) return d;
        if (auto d = eval_value(line_no, args[3], params, pat.rise_s); !d.ok()) return d;
        if (auto d = eval_value(line_no, args[4], params, pat.fall_s); !d.ok()) return d;
        if (auto d = eval_value(line_no, args[5], params, pat.bit_period_s); !d.ok()) return d;
        std::string bstr = unquote(args[6]);
        if (!bstr.empty() && (bstr[0] == 'b' || bstr[0] == 'B')) {
            bstr.erase(bstr.begin());
        }
        for (char c : bstr) {
            if (c == '_' || c == ' ') continue;
            if (c != '0' && c != '1') {
                return line_err(line_no, StatusCode::InvalidArgument,
                                "PAT bit pattern must contain only 0/1 (got '" + args[6] + "')");
            }
            pat.bits.push_back(c);
        }
        if (pat.bits.empty()) {
            return line_err(line_no, StatusCode::InvalidArgument, "PAT bit pattern cannot be empty");
        }
        for (std::size_t k = 7u; k < args.size(); ++k) {
            const std::string low_a = to_lower(args[k]);
            if (low_a.rfind("r=", 0) == 0) {
                double rv = 0.0;
                if (auto d = eval_value(line_no, args[k].substr(2u), params, rv); !d.ok()) return d;
                pat.repeat_count = static_cast<int>(std::llround(rv));
            } else if (low_a == "r" && k + 1u < args.size()) {
                double rv = 0.0;
                if (auto d = eval_value(line_no, args[++k], params, rv); !d.ok()) return d;
                pat.repeat_count = static_cast<int>(std::llround(rv));
            }
        }
        out_wf = std::move(pat);
        return Diagnostic::success();
    }

    std::vector<double> vals;
    vals.reserve(args.size());
    for (const auto& a : args) {
        double v = 0.0;
        if (auto d = eval_value(line_no, a, params, v); !d.ok()) return d;
        vals.push_back(v);
    }

    if (wf_kind_low == "pulse") {
        if (vals.size() < 2u || vals.size() > 8u) {
            return line_err(line_no, StatusCode::InvalidArgument, "PULSE requires 2..8 parameters");
        }
        core::PulseWaveform p{};
        p.v1 = vals[0];
        p.v2 = vals[1];
        if (vals.size() > 2u) p.delay_s = vals[2];
        if (vals.size() > 3u) p.rise_s = vals[3];
        if (vals.size() > 4u) p.fall_s = vals[4];
        if (vals.size() > 5u) p.width_s = vals[5];
        if (vals.size() > 6u) p.period_s = vals[6];
        if (vals.size() > 7u) {
            if (vals[7] < 0.0) {
                return line_err(line_no, StatusCode::InvalidArgument, "PULSE Ncycles must be >= 0");
            }
            p.ncycles = static_cast<std::size_t>(std::llround(vals[7]));
        }
        out_wf = p;
        return Diagnostic::success();
    }
    if (wf_kind_low == "sin" || wf_kind_low == "sine") {
        if (vals.size() < 3u || vals.size() > 7u) {
            return line_err(line_no, StatusCode::InvalidArgument, "SIN requires 3..7 parameters");
        }
        core::SineWaveform s{};
        s.offset = vals[0];
        s.amplitude = vals[1];
        s.freq_hz = vals[2];
        if (vals.size() > 3u) s.delay_s = vals[3];
        if (vals.size() > 4u) s.damping_per_s = vals[4];
        if (vals.size() > 5u) s.phase_deg = vals[5];
        if (vals.size() > 6u) {
            if (vals[6] < 0.0) {
                return line_err(line_no, StatusCode::InvalidArgument, "SIN Ncycles must be >= 0");
            }
            s.ncycles = static_cast<std::size_t>(std::llround(vals[6]));
        }
        out_wf = s;
        return Diagnostic::success();
    }
    if (wf_kind_low == "exp") {
        if (vals.size() < 2u || vals.size() > 6u) {
            return line_err(line_no, StatusCode::InvalidArgument, "EXP requires 2..6 parameters");
        }
        core::ExpWaveform e{};
        e.v1 = vals[0];
        e.v2 = vals[1];
        if (vals.size() > 2u) e.td1_s = vals[2];
        if (vals.size() > 3u) e.tau1_s = vals[3];
        if (vals.size() > 4u) e.td2_s = vals[4];
        else e.td2_s = e.td1_s + 10.0 * e.tau1_s;
        if (vals.size() > 5u) e.tau2_s = vals[5];
        else e.tau2_s = e.tau1_s;
        out_wf = e;
        return Diagnostic::success();
    }
    if (wf_kind_low == "sffm") {
        if (vals.size() < 3u || vals.size() > 5u) {
            return line_err(line_no, StatusCode::InvalidArgument, "SFFM requires 3..5 parameters");
        }
        core::SffmWaveform s{};
        s.offset = vals[0];
        s.amplitude = vals[1];
        s.carrier_hz = vals[2];
        if (vals.size() > 3u) s.mod_index = vals[3];
        if (vals.size() > 4u) s.signal_hz = vals[4];
        out_wf = s;
        return Diagnostic::success();
    }
    if (wf_kind_low == "am") {
        if (vals.size() < 4u || vals.size() > 5u) {
            return line_err(line_no, StatusCode::InvalidArgument, "AM requires 4..5 parameters (SA OC FM FC [TD])");
        }
        core::AmWaveform am{};
        am.sa = vals[0];
        am.oc = vals[1];
        am.fm_hz = vals[2];
        am.fc_hz = vals[3];
        if (vals.size() > 4u) am.delay_s = vals[4];
        out_wf = am;
        return Diagnostic::success();
    }
    if (wf_kind_low == "trnoise") {
        if (vals.size() < 2u || vals.size() > 8u) {
            return line_err(line_no, StatusCode::InvalidArgument, "TRNOISE requires 2..8 parameters (NA NT [NALPHA NAMP [RTSAM RTSCAPT RTSEMT [SEED]]])");
        }
        core::TrNoiseWaveform trn{};
        trn.na_rms = vals[0];
        trn.nt_s = vals[1];
        if (vals.size() > 2u) trn.nalpha = vals[2];
        if (vals.size() > 3u) trn.namp = vals[3];
        if (vals.size() == 5u) {
            trn.seed = static_cast<std::uint64_t>(std::llround(std::max(0.0, vals[4])));
        } else if (vals.size() == 8u) {
            trn.seed = static_cast<std::uint64_t>(std::llround(std::max(0.0, vals[7])));
        }
        out_wf = trn;
        return Diagnostic::success();
    }
    if (wf_kind_low == "trrandom") {
        if (vals.size() < 2u || vals.size() > 5u) {
            return line_err(line_no, StatusCode::InvalidArgument,
                            "TRRANDOM requires 2..5 parameters (TYPE TS [TD [PARAM1 [PARAM2]]])");
        }
        const int dist_type = static_cast<int>(std::llround(vals[0]));
        const double ts_s = vals[1];
        const double param1 = (vals.size() > 3u) ? vals[3] : 1.0;
        core::TrNoiseWaveform trn{};
        trn.nt_s = std::max(1.0e-12, ts_s);
        trn.na_rms = (dist_type == 1) ? (std::abs(param1) / std::sqrt(3.0)) : std::abs(param1);
        trn.seed = 0x52414e44ULL ^ static_cast<std::uint64_t>(line_no * 2654435761ULL);
        out_wf = trn;
        return Diagnostic::success();
    }
    return line_err(line_no, StatusCode::Unsupported, "unsupported transient waveform '" + wf_kind_low + "'");
}

struct SourceParasitics {
    double rser_ohms{0.0};
    double rpar_ohms{0.0};
    double cpar_farads{0.0};
    int port_num{0};
    double port_z0_ohms{50.0};
    double m_mult{1.0};
    std::vector<core::SourceTone> extra_tones{};
};

/* Parse V or I source specification tokens starting after p, n. */
Diagnostic parse_independent_source_tail(
    std::size_t line_no,
    const std::vector<std::string>& tokens,
    std::size_t start_idx,
    const ParamMap& params,
    const std::string& base_dir,
    double& out_dc,
    std::complex<double>& out_ac,
    std::optional<core::Waveform>& out_wf,
    SourceParasitics* out_parasitics = nullptr) {
    out_dc = 0.0;
    out_ac = {0.0, 0.0};
    out_wf.reset();
    if (out_parasitics != nullptr) *out_parasitics = SourceParasitics{};

    bool dc_set = false;
    std::size_t i = start_idx;
    while (i < tokens.size()) {
        const std::string& tok = tokens[i];
        const std::string low = to_lower(tok);

        /* Optional LTspice/ngspice key=value source clauses: Rser=, Rpar=, Cpar=, DC=, AC=, portnum=, z0=, M= */
        if (const std::size_t eq = tok.find('='); eq != std::string::npos) {
            const std::string k = to_lower(tok.substr(0, eq));
            const std::string vstr = tok.substr(eq + 1u);
            if (k == "m" || k == "mult" || k == "mfactor") {
                double mv = 1.0;
                if (auto d = eval_value(line_no, vstr, params, mv); !d.ok()) return d;
                if (mv <= 0.0) {
                    return line_err(line_no, StatusCode::InvalidArgument, "source multiplier " + k + " must be > 0");
                }
                if (out_parasitics != nullptr) out_parasitics->m_mult *= mv;
                ++i;
                continue;
            }
            if (k == "rser" || k == "rpar" || k == "cpar") {
                double pv = 0.0;
                if (auto d = eval_value(line_no, vstr, params, pv); !d.ok()) return d;
                if (pv < 0.0) {
                    return line_err(line_no, StatusCode::InvalidArgument, "source parasitic " + k + " must be >= 0");
                }
                if (out_parasitics != nullptr) {
                    if (k == "rser") out_parasitics->rser_ohms = pv;
                    else if (k == "rpar") out_parasitics->rpar_ohms = pv;
                    else out_parasitics->cpar_farads = pv;
                }
                ++i;
                continue;
            }
            if (k == "dc") {
                if (auto d = eval_value(line_no, vstr, params, out_dc); !d.ok()) return d;
                dc_set = true;
                ++i;
                continue;
            }
            if (k == "ac") {
                double mag = 0.0;
                if (auto d = eval_value(line_no, vstr, params, mag); !d.ok()) return d;
                out_ac = std::complex<double>{mag, 0.0};
                ++i;
                continue;
            }
            if (k == "portnum" || k == "port") {
                double pnum = 0.0;
                if (auto d = eval_value(line_no, vstr, params, pnum); !d.ok()) return d;
                if (pnum < 1.0) {
                    return line_err(line_no, StatusCode::InvalidArgument, "source portnum must be >= 1");
                }
                if (out_parasitics != nullptr) out_parasitics->port_num = static_cast<int>(std::llround(pnum));
                ++i;
                continue;
            }
            if (k == "z0" || k == "r0") {
                double z0 = 50.0;
                if (auto d = eval_value(line_no, vstr, params, z0); !d.ok()) return d;
                if (z0 <= 0.0) {
                    return line_err(line_no, StatusCode::InvalidArgument, "source port z0 must be > 0");
                }
                if (out_parasitics != nullptr) out_parasitics->port_z0_ohms = z0;
                ++i;
                continue;
            }
        }

        if (low == "dc") {
            if (i + 1u >= tokens.size()) {
                return line_err(line_no, StatusCode::InvalidArgument, "DC keyword missing value");
            }
            const std::string nxt_full = to_lower(tokens[i + 1u]);
            const std::size_t nlp = nxt_full.find('(');
            const std::string nxt_name = (nlp == std::string::npos) ? nxt_full : nxt_full.substr(0u, nlp);
            if (nxt_name == "pulse" || nxt_name == "sin" || nxt_name == "sine" || nxt_name == "pwl" || nxt_name == "exp" ||
                nxt_name == "sffm" || nxt_name == "am" || nxt_name == "trnoise" || nxt_name == "trrandom" ||
                nxt_name == "pat" || nxt_name == "tone" || nxt_name == "ac" ||
                nxt_name == "distof1" || nxt_name == "distof2" || nxt_name == "portnum" ||
                nxt_name == "port" || nxt_name == "z0") {
                out_dc = 0.0;
                dc_set = true;
                ++i;
                continue;
            }
            if (auto d = eval_value(line_no, tokens[i + 1u], params, out_dc); !d.ok()) return d;
            dc_set = true;
            i += 2u;
            continue;
        }
        if (low == "ac") {
            double mag = 1.0;
            double phase_deg = 0.0;
            ++i;
            if (i < tokens.size()) {
                double maybe_mag = 0.0;
                if (eval_value(line_no, tokens[i], params, maybe_mag).ok()) {
                    mag = maybe_mag;
                    ++i;
                    if (i < tokens.size()) {
                        double maybe_phase = 0.0;
                        if (eval_value(line_no, tokens[i], params, maybe_phase).ok()) {
                            phase_deg = maybe_phase;
                            ++i;
                        }
                    }
                }
            }
            const double rad = phase_deg * std::numbers::pi / 180.0;
            out_ac = std::complex<double>{mag * std::cos(rad), mag * std::sin(rad)};
            continue;
        }

        if (low == "portnum" || low == "port") {
            if (i + 1u >= tokens.size()) {
                return line_err(line_no, StatusCode::InvalidArgument, "PORTNUM keyword missing value");
            }
            double pnum = 0.0;
            if (auto d = eval_value(line_no, tokens[i + 1u], params, pnum); !d.ok()) return d;
            if (pnum < 1.0) {
                return line_err(line_no, StatusCode::InvalidArgument, "source portnum must be >= 1");
            }
            if (out_parasitics != nullptr) out_parasitics->port_num = static_cast<int>(std::llround(pnum));
            i += 2u;
            continue;
        }
        if (low == "z0") {
            if (i + 1u >= tokens.size()) {
                return line_err(line_no, StatusCode::InvalidArgument, "Z0 keyword missing value");
            }
            double z0 = 50.0;
            if (auto d = eval_value(line_no, tokens[i + 1u], params, z0); !d.ok()) return d;
            if (z0 <= 0.0) {
                return line_err(line_no, StatusCode::InvalidArgument, "source port z0 must be > 0");
            }
            if (out_parasitics != nullptr) out_parasitics->port_z0_ohms = z0;
            i += 2u;
            continue;
        }

        if (low == "distof1" || low == "distof2") {
            /* Standard SPICE3f5 / ngspice distortion excitation clauses: DISTOF1 [mag [phase]] */
            ++i;
            for (int k = 0; k < 2 && i < tokens.size(); ++k) {
                double dummy = 0.0;
                if (eval_value(line_no, tokens[i], params, dummy).ok()) {
                    ++i;
                } else {
                    break;
                }
            }
            continue;
        }

        const std::size_t lp = tok.find('(');
        std::string wf_name = (lp == std::string::npos) ? low : to_lower(tok.substr(0, lp));
        if (wf_name == "tone") {
            std::string arg_str;
            if (lp != std::string::npos) {
                if (tok.back() != ')') {
                    return line_err(line_no, StatusCode::InvalidArgument, "unterminated '(' in TONE");
                }
                arg_str = tok.substr(lp + 1u, tok.size() - lp - 2u);
                ++i;
            } else if (i + 1u < tokens.size() && !tokens[i + 1u].empty() && tokens[i + 1u].front() == '(') {
                const std::string& grp = tokens[i + 1u];
                if (grp.back() != ')') {
                    return line_err(line_no, StatusCode::InvalidArgument, "unterminated '(' in TONE");
                }
                arg_str = grp.substr(1u, grp.size() - 2u);
                i += 2u;
            } else {
                return line_err(line_no, StatusCode::InvalidArgument, "TONE requires (amp freq [phase_deg])");
            }
            const auto args = tokenize_spice_line(arg_str);
            if (args.size() < 2u || args.size() > 3u) {
                return line_err(line_no, StatusCode::InvalidArgument, "TONE requires 2 or 3 arguments: (amp freq [phase_deg])");
            }
            core::SourceTone tone{};
            if (auto d = eval_value(line_no, args[0], params, tone.amp); !d.ok()) return d;
            if (auto d = eval_value(line_no, args[1], params, tone.freq_hz); !d.ok()) return d;
            if (args.size() >= 3u) {
                if (auto d = eval_value(line_no, args[2], params, tone.phase_deg); !d.ok()) return d;
            }
            if (out_parasitics != nullptr) out_parasitics->extra_tones.push_back(tone);
            continue;
        }

        /* Check waveform: PULSE(...), SIN(...), PWL(...), EXP(...), SFFM(...), AM(...), TRNOISE(...), TRRANDOM(...), PAT(...) */
        if (wf_name == "pulse" || wf_name == "sin" || wf_name == "sine" || wf_name == "pwl" || wf_name == "exp" ||
            wf_name == "sffm" || wf_name == "am" || wf_name == "trnoise" || wf_name == "trrandom" ||
            wf_name == "pat") {
            std::string arg_str;
            if (lp != std::string::npos) {
                if (tok.back() == ')') {
                    arg_str = tok.substr(lp + 1u, tok.size() - lp - 2u);
                } else {
                    arg_str = tok.substr(lp + 1u);
                }
                ++i;
            } else if (i + 1u < tokens.size() && !tokens[i + 1u].empty() && tokens[i + 1u].front() == '(') {
                const std::string& grp = tokens[i + 1u];
                arg_str = (grp.back() == ')') ? grp.substr(1u, grp.size() - 2u) : grp.substr(1u);
                i += 2u;
            } else {
                /* Bare argument list until end or next keyword */
                ++i;
                while (i < tokens.size()) {
                    const std::string nxt = to_lower(tokens[i]);
                    if (nxt == "dc" || nxt == "ac" || nxt == "distof1" || nxt == "distof2" ||
                        nxt.rfind("dc=", 0) == 0 || nxt.rfind("ac=", 0) == 0 ||
                        nxt.rfind("portnum=", 0) == 0 || nxt.rfind("z0=", 0) == 0 ||
                        nxt.rfind("rser=", 0) == 0 || nxt.rfind("m=", 0) == 0 ||
                        nxt.rfind("rpar=", 0) == 0 || nxt.rfind("cpar=", 0) == 0) {
                        break;
                    }
                    if (!arg_str.empty()) arg_str.push_back(' ');
                    arg_str += tokens[i++];
                }
            }
            /* Allow trailing PWL/PAT modifiers (R=..., TD=..., TIME_SCALE_FACTOR=..., REPEAT...) immediately after PWL(...)/PAT(...) */
            if (wf_name == "pwl" || wf_name == "pat") {
                while (i < tokens.size()) {
                    const std::string nxt = to_lower(tokens[i]);
                    if (nxt.rfind("r=", 0) == 0 || nxt.rfind("td=", 0) == 0 || nxt.rfind("file=", 0) == 0 ||
                        nxt.rfind("time_scale_factor=", 0) == 0 || nxt.rfind("value_scale_factor=", 0) == 0 ||
                        nxt.rfind("tsf=", 0) == 0 || nxt.rfind("vsf=", 0) == 0) {
                        if (!arg_str.empty()) arg_str.push_back(' ');
                        arg_str += tokens[i++];
                    } else if ((nxt == "r" || nxt == "td" || nxt == "file") && i + 1u < tokens.size()) {
                        if (!arg_str.empty()) arg_str.push_back(' ');
                        arg_str += tokens[i++];
                        arg_str.push_back(' ');
                        arg_str += tokens[i++];
                    } else if (nxt == "repeat") {
                        while (i < tokens.size()) {
                            const std::string rt = to_lower(tokens[i]);
                            if (!arg_str.empty()) arg_str.push_back(' ');
                            arg_str += tokens[i++];
                            if (rt == "endrepeat") break;
                        }
                    } else {
                        break;
                    }
                }
            }
            const auto args = tokenize_spice_line(arg_str);
            core::Waveform wf;
            if (auto d = parse_waveform_spec(line_no, wf_name, args, params, base_dir, wf); !d.ok()) return d;
            out_wf = std::move(wf);
            continue;
        }

        if (!dc_set) {
            if (auto d = eval_value(line_no, tok, params, out_dc); !d.ok()) return d;
            dc_set = true;
            ++i;
            continue;
        }
        return line_err(line_no, StatusCode::InvalidArgument, "unexpected token '" + tok + "' in source");
    }

    /* SPICE3f5 / ngspice / Xyce / LTspice rule: when DC is omitted on a source with a transient
     * waveform (e.g., PULSE(5 0 ...), SIN(vo va ...), PWL(0 v0 ...)), the DC operating point value
     * equals the waveform value at t=0. */
    if (!dc_set && out_wf.has_value()) {
        out_dc = core::evaluate_waveform(*out_wf, 0.0);
    }
    return Diagnostic::success();
}

Diagnostic parse_model_directive(
    std::size_t line_no,
    const std::vector<std::string>& tokens,
    const ParamMap& params,
    ElaboratorState& state) {
    if (tokens.size() < 3u) {
        return line_err(line_no, StatusCode::InvalidArgument, ".MODEL requires name and type");
    }
    const std::string model_name = to_lower(tokens[1]);
    std::string type_tok = tokens[2];
    std::string param_body;
    std::size_t body_start = 3u;

    /* LTspice / PSpice / HSPICE model inheritance:
     *   .MODEL new_name AKO:base_name [TYPE] (override_key=val ...) */
    std::vector<std::string> inherited_kv;
    std::string inherited_type;
    const std::string t2_low = to_lower(type_tok);
    if (t2_low.rfind("ako:", 0) == 0) {
        std::string base_name = t2_low.substr(4u);
        if (base_name.empty()) {
            if (tokens.size() < 4u) {
                return line_err(line_no, StatusCode::InvalidArgument, ".MODEL AKO: missing base model name");
            }
            base_name = to_lower(tokens[3]);
            body_start = 4u;
        }
        const auto bit = state.model_raw_sources.find(base_name);
        if (bit == state.model_raw_sources.end()) {
            return line_err(line_no, StatusCode::InvalidArgument,
                            ".MODEL '" + model_name + "' references unknown AKO base model '" + base_name + "'");
        }
        inherited_type = bit->second.first;
        inherited_kv = bit->second.second;
        type_tok = inherited_type;

        /* Optional explicit type or TYPE(...) immediately after AKO:base_name */
        if (body_start < tokens.size()) {
            const std::string& nxt = tokens[body_start];
            const std::size_t nlp = nxt.find('(');
            const std::string head = (nlp == std::string::npos) ? nxt : nxt.substr(0, nlp);
            if (!head.empty() && head.find('=') == std::string::npos && nxt.front() != '(') {
                if (nlp != std::string::npos) {
                    param_body = (nxt.back() == ')')
                                     ? nxt.substr(nlp + 1u, nxt.size() - nlp - 2u)
                                     : nxt.substr(nlp + 1u);
                }
                type_tok = head;
                ++body_start;
            }
        }
    } else {
        const std::size_t lp = type_tok.find('(');
        if (lp != std::string::npos) {
            param_body = (type_tok.back() == ')')
                             ? type_tok.substr(lp + 1u, type_tok.size() - lp - 2u)
                             : type_tok.substr(lp + 1u);
            type_tok = type_tok.substr(0, lp);
        }
    }
    for (std::size_t i = body_start; i < tokens.size(); ++i) {
        std::string t = tokens[i];
        if (!t.empty() && t.front() == '(') {
            t = (t.back() == ')') ? t.substr(1u, t.size() - 2u) : t.substr(1u);
        }
        if (!param_body.empty()) param_body.push_back(' ');
        param_body += t;
    }

    const std::string type_low = to_lower(type_tok);
    std::vector<std::string> kv_tokens = std::move(inherited_kv);
    const auto raw_kv = tokenize_spice_line(param_body);
    /* Coalesce bracketed array parameter values (e.g. coef=[0.1 1 2]) strictly inside .MODEL
     * so global A-device port vector tokenization ([b0 b1 b2 b3]) remains untouched. */
    std::vector<std::string> own_kv;
    own_kv.reserve(raw_kv.size());
    for (std::size_t i = 0; i < raw_kv.size(); ++i) {
        std::string tok = raw_kv[i];
        const std::size_t eq = tok.find('=');
        if (eq != std::string::npos) {
            std::string rhs = tok.substr(eq + 1u);
            if (!rhs.empty() && rhs.front() == '[' && rhs.find(']') == std::string::npos) {
                while (i + 1u < raw_kv.size()) {
                    tok.push_back(' ');
                    tok += raw_kv[++i];
                    if (raw_kv[i].find(']') != std::string::npos) break;
                }
            } else if (rhs.empty() && i + 1u < raw_kv.size()) {
                tok += raw_kv[++i];
                if (raw_kv[i].find('[') != std::string::npos && raw_kv[i].find(']') == std::string::npos) {
                    while (i + 1u < raw_kv.size()) {
                        tok.push_back(' ');
                        tok += raw_kv[++i];
                        if (raw_kv[i].find(']') != std::string::npos) break;
                    }
                }
            }
        }
        own_kv.push_back(std::move(tok));
    }
    kv_tokens.insert(kv_tokens.end(), own_kv.begin(), own_kv.end());
    state.model_raw_sources[model_name] = std::make_pair(type_low, kv_tokens);

    if (type_low == "d" || type_low == "tunnel" || type_low == "tdiode" ||
        type_low == "juncap200" || type_low == "juncap") {
        const bool is_juncap = (type_low == "juncap200" || type_low == "juncap");
        ModelDef def{};
        def.kind = ModelDef::Kind::Diode;
        def.diode_template.gmin_siemens = 0.0;
        if (is_juncap) {
            def.diode_template.is_amps = 1.0e-14;
            def.diode_template.n_emission = 1.0;
            def.diode_template.cjo_farads = 1.0e-12;
        }
        if (type_low == "tunnel" || type_low == "tdiode") {
            /* Sensible Ge 1N3716 Esaki tunnel diode defaults when instantiated as .MODEL ... TUNNEL */
            def.diode_template.ip_amps = 4.7e-3;
            def.diode_template.vp_volts = 0.065;
            def.diode_template.iv_amps = 0.6e-3;
            def.diode_template.vv_volts = 0.35;
            def.diode_template.vex_volts = 0.06;
            def.diode_template.is_amps = 1.0e-10;
            def.diode_template.n_emission = 1.5;
            def.diode_template.rs_ohms = 1.5;
            def.diode_template.cjo_farads = 25.0e-12;
        }
        for (const auto& kv : kv_tokens) {
            const std::string low_tok = to_lower(kv);
            if (low_tok == "noiseless") {
                def.diode_template.noiseless = true;
                continue;
            }
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL D, got '" + kv + "'");
            }
            const std::string k = to_lower(kv.substr(0, eq));
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "is") def.diode_template.is_amps = v;
            else if (k == "n") def.diode_template.n_emission = v;
            else if (k == "vt") {
                def.diode_template.vt_volts = v;
                def.diode_template.vt_explicit = true;
            } else if (k == "rs") def.diode_template.rs_ohms = v;
            else if (k == "bv") def.diode_template.bv_volts = std::abs(v);
            else if (k == "ibv") def.diode_template.ibv_amps = std::abs(v);
            else if (k == "nbv") def.diode_template.nbv = v;
            else if (k == "cjo" || k == "cj0") def.diode_template.cjo_farads = v;
            else if (k == "vj" || k == "pb") def.diode_template.vj_volts = v;
            else if (k == "m") def.diode_template.m_grading = v;
            else if (k == "fc") def.diode_template.fc = v;
            else if (k == "tt") def.diode_template.tt_s = v;
            else if (k == "isr") def.diode_template.isr_amps = v;
            else if (k == "nr") def.diode_template.nr = v;
            else if (k == "ikf") def.diode_template.ikf_amps = v;
            else if (k == "eg") def.diode_template.eg_ev = v;
            else if (k == "xti") def.diode_template.xti = v;
            else if (k == "tnom" || k == "tref") def.diode_template.tnom_c = v;
            else if (k == "trs1" || k == "trs") def.diode_template.trs1 = v;
            else if (k == "trs2") def.diode_template.trs2 = v;
            else if (k == "tbv1" || k == "tcv") def.diode_template.tbv1 = v;
            else if (k == "tbv2") def.diode_template.tbv2 = v;
            else if (k == "kf") def.diode_template.kf = v;
            else if (k == "af") def.diode_template.af = v;
            else if (k == "gmin") def.diode_template.gmin_siemens = v;
            else if (k == "ip") def.diode_template.ip_amps = v;
            else if (k == "vp") def.diode_template.vp_volts = v;
            else if (k == "iv") def.diode_template.iv_amps = v;
            else if (k == "vv") def.diode_template.vv_volts = v;
            else if (k == "vex") def.diode_template.vex_volts = v;
            else if (k == "noiseless") def.diode_template.noiseless = (v != 0.0);
            else if (k == "level" || k == "tlev" || k == "tlevc" || k == "cta" || k == "ctp" ||
                     k == "tikf" || k == "tm1" || k == "tm2" || k == "ttt1" || k == "ttt2" ||
                     k == "rth0" || k == "cth0" || k == "v_max" || k == "i_max" || k == "p_max" ||
                     k == "bv_max" || k == "cjp" || k == "php" || k == "mjsw" || k == "ik" ||
                     k == "ikr" || k == "jtw" || k == "jt" || k == "nlev" || k == "ibvl" ||
                     k == "nbvl" || k == "pj" || k == "lm" || k == "lp" || k == "wm" || k == "wp" ||
                     k == "xom" || k == "xm" || k == "xp" || k == "tbreak" || k == "vpk" ||
                     k == "ipk" || k == "jsw" || k == "isw" || k == "fcs" || k == "ns" ||
                     k == "fcsw" || k == "vjsw" || k == "cjsw" || is_juncap) {
                /* Accepted canonical SPICE3f5/ngspice diode level/sidewall/temp/SOA/JUNCAP200 parameter. */
            } else {
                return line_err(line_no, StatusCode::InvalidArgument, "unsupported diode .MODEL parameter '" + k + "'");
            }
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    if (type_low == "sw" || type_low == "vswitch" || type_low == "switch") {
        ModelDef def{};
        def.kind = ModelDef::Kind::Switch;
        if (type_low == "switch") {
            def.switch_template.is_generic_switch = true;
        }
        std::optional<double> von;
        std::optional<double> voff;
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL SW");
            }
            const std::string k = to_lower(kv.substr(0, eq));
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "vt") def.switch_template.vt_volts = v;
            else if (k == "vh") {
                if (v < 0.0) {
                    def.switch_template.vh_volts = -v;
                    def.switch_template.hysteresis = false;
                } else {
                    def.switch_template.vh_volts = v;
                }
            } else if (k == "ron") def.switch_template.ron_ohms = v;
            else if (k == "roff") def.switch_template.roff_ohms = v;
            else if (k == "ilimit") def.switch_template.ilimit_amps = std::max(0.0, v);
            else if (k == "von" || k == "on") von = v;
            else if (k == "voff" || k == "off") voff = v;
            else if (k == "hyst" || k == "hysteresis") def.switch_template.hysteresis = (v != 0.0);
            else if (k == "level") { /* Accept optional switch LEVEL metadata */ }
            else {
                return line_err(line_no, StatusCode::InvalidArgument, "unsupported SW .MODEL parameter '" + k + "'");
            }
        }
        if (von.has_value() || voff.has_value()) {
            const double v_on = von.value_or(1.0);
            const double v_off = voff.value_or(0.0);
            def.switch_template.vt_volts = 0.5 * (v_on + v_off);
            def.switch_template.vh_volts = std::max(
                1.0e-6, (def.switch_template.is_generic_switch ? 0.5 : 0.25) * std::abs(v_on - v_off));
            def.switch_template.invert = (v_on < v_off);
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    if (type_low == "csw" || type_low == "iswitch") {
        ModelDef def{};
        def.kind = ModelDef::Kind::CurrentSwitch;
        std::optional<double> ion;
        std::optional<double> ioff;
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL CSW");
            }
            const std::string k = to_lower(kv.substr(0, eq));
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "it") def.cswitch_template.it_amps = v;
            else if (k == "ih") {
                if (v < 0.0) {
                    def.cswitch_template.ih_amps = -v;
                    def.cswitch_template.hysteresis = false;
                } else {
                    def.cswitch_template.ih_amps = v;
                }
            } else if (k == "ron") def.cswitch_template.ron_ohms = v;
            else if (k == "roff") def.cswitch_template.roff_ohms = v;
            else if (k == "ion") ion = v;
            else if (k == "ioff") ioff = v;
            else if (k == "hyst" || k == "hysteresis") def.cswitch_template.hysteresis = (v != 0.0);
            else {
                return line_err(line_no, StatusCode::InvalidArgument, "unsupported CSW .MODEL parameter '" + k + "'");
            }
        }
        if (ion.has_value() || ioff.has_value()) {
            const double i_on = ion.value_or(1.0e-3);
            const double i_off = ioff.value_or(0.0);
            def.cswitch_template.it_amps = 0.5 * (i_on + i_off);
            def.cswitch_template.ih_amps = std::max(1.0e-9, 0.25 * std::abs(i_on - i_off));
            def.cswitch_template.invert = (i_on < i_off);
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    if (type_low == "vdmos") {
        ModelDef def{};
        def.kind = ModelDef::Kind::Vdmos;
        for (const auto& kv : kv_tokens) {
            const std::string low_tok = to_lower(kv);
            if (low_tok == "pchan") {
                def.vdmos_template.is_pchan = true;
                continue;
            }
            if (low_tok == "nchan") {
                def.vdmos_template.is_pchan = false;
                continue;
            }
            if (low_tok == "noiseless") {
                def.vdmos_template.noiseless = true;
                continue;
            }
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL VDMOS, got '" + kv + "'");
            }
            const std::string k = to_lower(kv.substr(0, eq));
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "vto" || k == "vt0" || k == "vth0") def.vdmos_template.vto_volts = v;
            else if (k == "kp") def.vdmos_template.kp_a_per_v2 = v;
            else if (k == "lambda") def.vdmos_template.lambda_per_v = v;
            else if (k == "theta") def.vdmos_template.theta_per_v = v;
            else if (k == "ksubthres" || k == "ksub") def.vdmos_template.ksubthres_volts = v;
            else if (k == "rd") def.vdmos_template.rd_ohms = v;
            else if (k == "rs") def.vdmos_template.rs_ohms = v;
            else if (k == "rg") def.vdmos_template.rg_ohms = v;
            else if (k == "rb") def.vdmos_template.rb_ohms = v;
            else if (k == "rq") def.vdmos_template.rq_ohms = std::max(0.0, v);
            else if (k == "vq") def.vdmos_template.vq_volts = std::max(0.0, v);
            else if (k == "tox") def.vdmos_template.tox_m = std::max(0.0, v);
            else if (k == "cgs" || k == "cgso") def.vdmos_template.cgs_farads = v;
            else if (k == "cgdmax") def.vdmos_template.cgdmax_farads = v;
            else if (k == "cgdmin") def.vdmos_template.cgdmin_farads = v;
            else if (k == "a") def.vdmos_template.a_cgd = v;
            else if (k == "cjo" || k == "cj0") def.vdmos_template.cjo_farads = v;
            else if (k == "vj" || k == "pb") def.vdmos_template.vj_volts = v;
            else if (k == "m") def.vdmos_template.m_grading = v;
            else if (k == "fc") def.vdmos_template.fc = v;
            else if (k == "is") def.vdmos_template.is_amps = v;
            else if (k == "n") def.vdmos_template.n_emission = v;
            else if (k == "tt") def.vdmos_template.tt_s = v;
            else if (k == "bv") def.vdmos_template.bv_volts = std::abs(v);
            else if (k == "ibv") def.vdmos_template.ibv_amps = std::abs(v);
            else if (k == "tnom" || k == "tref") def.vdmos_template.tnom_c = v;
            else if (k == "vtotc" || k == "tcvth" || k == "tcv") def.vdmos_template.vtotc_v_per_k = v;
            else if (k == "kptc" || k == "mu") def.vdmos_template.kptc = v;
            else if (k == "eg") def.vdmos_template.eg_ev = v;
            else if (k == "xti") def.vdmos_template.xti = v;
            else if (k == "noiseless") def.vdmos_template.noiseless = (v != 0.0);
            else if (k == "rds" || k == "vds_max" || k == "vgs_max" || k == "vgd_max" ||
                     k == "vgb_max" || k == "vbs_max" || k == "vbd_max" || k == "id_max" || k == "pd_max" ||
                     k == "mfg" || k == "vds" || k == "ron" || k == "qg" || k == "rthjc" || k == "rthca" ||
                     k == "m_triode" || k == "mtriode" || k == "triode" || k == "subshift" || k == "tksubthres" ||
                     k == "tgs" || k == "tgd" || k == "rth0" || k == "cth0" || k == "rtj" || k == "ctj" ||
                     k == "tc1" || k == "tc2" || k == "trb1" || k == "trb2" || k == "trd1" || k == "trd2" ||
                     k == "trs1" || k == "trs2" || k == "trg1" || k == "trg2" || k == "kf" || k == "af" ||
                     k == "nlev" || k == "gdsnoi" || k == "rb_temp" || k == "rs_temp" || k == "rd_temp" || k == "rg_temp" ||
                     k == "texp0" || k == "texp1" || k == "cthj" || k == "rthja" || k == "rthcs" || k == "rthsa" ||
                     k == "cthjc" || k == "cthca" || k == "thermal" || k == "tj_max" || k == "t_max" || k == "bv_max" ||
                     k == "nbv" || k == "ibvl" || k == "nbvl") {
                /* Canonical LTspice/ngspice VDMOS leakage/triode/thermal/rating metadata. */
            }
            else {
                return line_err(line_no, StatusCode::InvalidArgument, "unsupported VDMOS .MODEL parameter '" + k + "'");
            }
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    if (type_low == "nmos" || type_low == "pmos") {
        ModelDef def{};
        def.kind = ModelDef::Kind::Mosfet;
        def.mosfet_template.is_pmos = (type_low == "pmos");
        def.mosfet_template.vth0_volts = def.mosfet_template.is_pmos ? -0.7 : 0.7;
        def.mosfet_template.u0_m2_per_vs = def.mosfet_template.is_pmos ? 0.015 : 0.045;
        bool vth_explicit = false;
        bool kp_explicit = false;
        bool u0_explicit = false;
        /* Pre-scan LEVEL so BSIM3/BSIM4 and Level 1-3 extended parameters can be validated accurately
         * regardless of parameter ordering in the .MODEL card. */
        int prescan_level = 1;
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq != std::string::npos && to_lower(kv.substr(0, eq)) == "level") {
                double lv = 1.0;
                if (eval_value(line_no, kv.substr(eq + 1u), params, lv).ok()) {
                    prescan_level = static_cast<int>(std::llround(lv));
                }
            }
        }
        if (prescan_level == 4 || prescan_level == 5 || prescan_level == 8 || prescan_level == 9 ||
            prescan_level == 10 || prescan_level == 55 || prescan_level == 56 || prescan_level == 57) {
            prescan_level = 49;
        }
        const bool is_mapped_compact =
            (prescan_level == 44 || prescan_level == 70 || prescan_level == 77 ||
             prescan_level == 102 || prescan_level == 103 || prescan_level == 107 ||
             prescan_level == 108 || prescan_level == 110 || prescan_level == 111 ||
             prescan_level == 260 || prescan_level == 301 || prescan_level == 1031 ||
             prescan_level == 10240 || prescan_level == 70450 || prescan_level == 70470);
        if (prescan_level == 14 || is_mapped_compact) prescan_level = 54;
        if (prescan_level == 18) {
            /* Xyce LEVEL=18 Power VDMOS: route to native VdmosSpec with Xyce parameter aliases. */
            ModelDef vdef{};
            vdef.kind = ModelDef::Kind::Vdmos;
            vdef.vdmos_is_level18 = true;
            vdef.vdmos_template.is_pchan = (type_low == "pmos");
            vdef.vdmos_template.vto_volts = vdef.vdmos_template.is_pchan ? -3.0 : 3.0;
            bool vkp_explicit = false;
            double v_u0 = 0.0;
            bool vu0_explicit = false;
            for (const auto& kv : kv_tokens) {
                const std::size_t eq = kv.find('=');
                if (eq == std::string::npos) {
                    const std::string low = to_lower(kv);
                    if (low == "noiseless") { vdef.vdmos_template.noiseless = true; continue; }
                    return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL " + type_tok);
                }
                const std::string k = to_lower(kv.substr(0, eq));
                double v = 0.0;
                if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
                if (k == "level") { continue; }
                else if (k == "vto" || k == "vt0" || k == "vth0") vdef.vdmos_template.vto_volts = v;
                else if (k == "kp") { vdef.vdmos_template.kp_a_per_v2 = v; vkp_explicit = true; }
                else if (k == "u0" || k == "uo") { v_u0 = (v > 1.0) ? (v * 1.0e-4) : v; vu0_explicit = true; }
                else if (k == "tox") vdef.vdmos_template.tox_m = std::max(0.0, v);
                else if (k == "lambda") vdef.vdmos_template.lambda_per_v = v;
                else if (k == "theta") vdef.vdmos_template.theta_per_v = v;
                else if (k == "rd") vdef.vdmos_template.rd_ohms = std::max(0.0, v);
                else if (k == "rs") vdef.vdmos_template.rs_ohms = std::max(0.0, v);
                else if (k == "rg") vdef.vdmos_template.rg_ohms = std::max(0.0, v);
                else if (k == "rb") vdef.vdmos_template.rb_ohms = std::max(0.0, v);
                else if (k == "rq") vdef.vdmos_template.rq_ohms = std::max(0.0, v);
                else if (k == "vq") vdef.vdmos_template.vq_volts = std::max(0.0, v);
                else if (k == "cgs" || k == "cgso") vdef.vdmos_template.cgs_farads = std::max(0.0, v);
                else if (k == "cgdmax" || k == "cgdo") vdef.vdmos_template.cgdmax_farads = std::max(0.0, v);
                else if (k == "cgdmin") vdef.vdmos_template.cgdmin_farads = std::max(0.0, v);
                else if (k == "a") vdef.vdmos_template.a_cgd = v;
                else if (k == "cjo" || k == "cj0" || k == "cj") vdef.vdmos_template.cjo_farads = std::max(0.0, v);
                else if (k == "vj" || k == "pb") vdef.vdmos_template.vj_volts = std::max(0.1, v);
                else if (k == "m" || k == "mj") vdef.vdmos_template.m_grading = std::clamp(v, 0.05, 0.95);
                else if (k == "fc") vdef.vdmos_template.fc = std::clamp(v, 0.05, 0.95);
                else if (k == "is") vdef.vdmos_template.is_amps = std::max(1.0e-18, v);
                else if (k == "n") vdef.vdmos_template.n_emission = std::max(0.1, v);
                else if (k == "tt") vdef.vdmos_template.tt_s = std::max(0.0, v);
                else if (k == "bv") vdef.vdmos_template.bv_volts = std::abs(v);
                else if (k == "ibv") vdef.vdmos_template.ibv_amps = std::abs(v);
                else if (k == "tnom" || k == "tref") vdef.vdmos_template.tnom_c = v;
                else if (k == "vtotc" || k == "tcvth" || k == "tcv") vdef.vdmos_template.vtotc_v_per_k = v;
                else if (k == "kptc" || k == "mu") vdef.vdmos_template.kptc = v;
                else if (k == "eg") vdef.vdmos_template.eg_ev = v;
                else if (k == "xti") vdef.vdmos_template.xti = v;
                else if (k == "noiseless") vdef.vdmos_template.noiseless = (v != 0.0);
                else if (k == "cv" || k == "cve" || k == "sigma0" || k == "vmax" || k == "delta" ||
                         k == "phi" || k == "gamma" || k == "w" || k == "l" || k == "ld" || k == "wd" ||
                         k == "nsub" || k == "nss" || k == "tpg" || k == "cgbo" || k == "cjsw" ||
                         k == "mjsw" || k == "js" || k == "cbd" || k == "cbs" || k == "rsh" ||
                         k == "kf" || k == "af" || k == "kappa" || k == "eta" || k == "nfs" ||
                         k == "xj" || k == "uexp" || k == "ucrit" || k == "neff" || k == "mfactor" ||
                         k == "rds" || k == "subshift" || k == "ksubthres" || k == "ksub") {
                    /* Accepted Xyce LEVEL=18 VDMOS physical/parasitic parameters. */
                } else {
                    return line_err(line_no, StatusCode::InvalidArgument,
                                    "unsupported VDMOS LEVEL=18 .MODEL parameter '" + k + "'");
                }
            }
            if (!vkp_explicit && vu0_explicit && vdef.vdmos_template.tox_m > 0.0) {
                constexpr double kEpsOx = 3.9 * 8.854187817e-12;
                vdef.vdmos_template.kp_a_per_v2 = std::max(1.0e-9, v_u0 * kEpsOx / vdef.vdmos_template.tox_m);
            }
            state.register_model(model_name, std::move(vdef));
            return Diagnostic::success();
        }
        const bool is_bsim_foundry = (prescan_level == 49 || prescan_level == 54);
        const bool is_l1236 = (prescan_level == 1 || prescan_level == 2 || prescan_level == 3 || prescan_level == 6);
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL " + type_tok);
            }
            const std::string k = to_lower(kv.substr(0, eq));
            if (k == "version" && is_bsim_foundry) {
                /* Accept BSIM3/BSIM4 dotted version tags like version=3.3.0 or version=4.8.2. */
                continue;
            }
            if (k == "tempmodel") {
                /* Accept MOSFET TEMPMODEL string tags such as QUADRATIC, LINEAR, or DEFAULT. */
                continue;
            }
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "level") {
                int lvl = static_cast<int>(std::llround(v));
                if (lvl == 4 || lvl == 5 || lvl == 8 || lvl == 9 ||
                    lvl == 10 || lvl == 55 || lvl == 56 || lvl == 57) {
                    lvl = 49;
                }
                if (lvl == 14 || lvl == 44 || lvl == 70 || lvl == 77 || lvl == 102 || lvl == 103 ||
                    lvl == 107 || lvl == 108 || lvl == 110 || lvl == 111 || lvl == 260 || lvl == 301 ||
                    lvl == 1031 || lvl == 10240 || lvl == 70450 || lvl == 70470) {
                    lvl = 54;
                }
                if (lvl != 1 && lvl != 2 && lvl != 3 && lvl != 6 && lvl != 49 && lvl != 54) {
                    return line_err(
                        line_no,
                        StatusCode::Unsupported,
                        "unsupported MOSFET LEVEL=" + std::to_string(lvl) +
                            " in .MODEL '" + model_name +
                            "' (supported native levels: 1, 2, 3, 6, 4/5/8/9/10/49/55-57 BSIM/BSIM3SOI, 14/54 BSIM4, 18 VDMOS, mapped 44/70/77/102/103/107/108/110/111/260/301/1031/10240/70450/70470; or use .OSDI)");
                }
                def.mosfet_template.level = lvl;
            } else if (k == "vto" || k == "vt0" || k == "vth0") {
                def.mosfet_template.vth0_volts = v;
                vth_explicit = true;
            } else if (k == "kp") {
                def.mosfet_template.kp_a_per_v2 = v;
                kp_explicit = true;
            } else if (k == "gamma") {
                def.mosfet_template.gamma_v12 = v;
            } else if (k == "phi") {
                def.mosfet_template.phi_volts = v;
            } else if (k == "lambda") {
                def.mosfet_template.lambda_per_v = v;
            } else if (k == "theta") {
                def.mosfet_template.theta_per_v = v;
            } else if (k == "vmax") {
                def.mosfet_template.vmax_m_per_s = v;
            } else if (k == "kappa") {
                def.mosfet_template.kappa = v;
            } else if (k == "eta") {
                if (is_l1236) def.mosfet_template.eta_l3 = v;
            } else if (k == "kc") {
                def.mosfet_template.kc_l6 = v;
            } else if (k == "nc") {
                def.mosfet_template.nc_l6 = v;
            } else if (k == "kv") {
                def.mosfet_template.kv_l6 = v;
            } else if (k == "nv") {
                def.mosfet_template.nv_l6 = v;
            } else if (k == "lambda0") {
                def.mosfet_template.lambda0_l6 = v;
            } else if (k == "lambda1") {
                def.mosfet_template.lambda1_l6 = v;
            } else if (k == "sigma") {
                def.mosfet_template.sigma_l6 = v;
            } else if (k == "gamma1") {
                def.mosfet_template.gamma1_l6 = v;
            } else if (k == "ncx") {
                def.mosfet_template.ncx_l6 = v;
            } else if (k == "ld") {
                def.mosfet_template.ld_m = v;
            } else if (k == "wd") {
                def.mosfet_template.wd_m = v;
            } else if (k == "rd") {
                def.mosfet_template.rd_ohms = v;
            } else if (k == "rs") {
                def.mosfet_template.rs_ohms = v;
            } else if (k == "tox" || k == "toxe" || (is_mapped_compact && (k == "toxo" || k == "eot" || k == "toxg"))) {
                def.mosfet_template.tox_m = (is_bsim_foundry && v > 1.0e-4) ? (v * 1.0e-6) : v;
            } else if (k == "u0" || k == "uo" || (is_mapped_compact && (k == "mueo" || k == "mue"))) {
                /* Standard SPICE BSIM/MOS decks specify U0 in cm^2/(V*s) (e.g. 450); accept SI <= 1.0 too. */
                def.mosfet_template.u0_m2_per_vs = (v > 1.0) ? (v * 1.0e-4) : v;
                u0_explicit = true;
            } else if (k == "vsat") {
                def.mosfet_template.vsat_m_per_s = v;
            } else if (k == "k1") {
                def.mosfet_template.k1_v12 = v;
            } else if (k == "k2") {
                def.mosfet_template.k2 = v;
            } else if (k == "ua") {
                def.mosfet_template.ua_m_per_v = v;
            } else if (k == "ub") {
                def.mosfet_template.ub_m2_per_v2 = v;
            } else if (k == "uc") {
                def.mosfet_template.uc_m_per_v2 = v;
            } else if (k == "eta0") {
                def.mosfet_template.eta0 = v;
            } else if (k == "pclm") {
                def.mosfet_template.pclm = v;
            } else if (k == "voff") {
                def.mosfet_template.voff_volts = v;
            } else if (k == "nfactor") {
                def.mosfet_template.nfactor = v;
            } else if (k == "rdsw") {
                def.mosfet_template.rdsw_ohm_um = v;
            } else if (k == "delta") {
                def.mosfet_template.delta_vds = v;
            } else if (k == "cgso") {
                def.mosfet_template.cgso_f_per_m = v;
            } else if (k == "cgdo") {
                def.mosfet_template.cgdo_f_per_m = v;
            } else if (k == "cgbo") {
                def.mosfet_template.cgbo_f_per_m = v;
            } else if (k == "cbd") {
                def.mosfet_template.cbd_farads = v;
            } else if (k == "cbs") {
                def.mosfet_template.cbs_farads = v;
            } else if (k == "is") {
                def.mosfet_template.js_amps = v;
                def.mosfet_js_density = 0.0;
            } else if (k == "js" || k == "jss" || k == "jsd") {
                def.mosfet_js_density = std::max(0.0, v);
            } else if (k == "lmin") {
                def.lmin_m = v;
                def.has_bin_bounds = true;
            } else if (k == "lmax") {
                def.lmax_m = v;
                def.has_bin_bounds = true;
            } else if (k == "wmin") {
                def.wmin_m = v;
                def.has_bin_bounds = true;
            } else if (k == "wmax") {
                def.wmax_m = v;
                def.has_bin_bounds = true;
            } else if (k == "binunit") {
                def.mosfet_bin_deltas.binunit = static_cast<int>(std::llround(v));
            } else if (k == "lvth0") { def.mosfet_bin_deltas.l_vth0 = v;
            } else if (k == "wvth0") { def.mosfet_bin_deltas.w_vth0 = v;
            } else if (k == "pvth0") { def.mosfet_bin_deltas.p_vth0 = v;
            } else if (k == "lu0") { def.mosfet_bin_deltas.l_u0 = v;
            } else if (k == "wu0") { def.mosfet_bin_deltas.w_u0 = v;
            } else if (k == "pu0") { def.mosfet_bin_deltas.p_u0 = v;
            } else if (k == "lk1") { def.mosfet_bin_deltas.l_k1 = v;
            } else if (k == "wk1") { def.mosfet_bin_deltas.w_k1 = v;
            } else if (k == "pk1") { def.mosfet_bin_deltas.p_k1 = v;
            } else if (k == "lk2") { def.mosfet_bin_deltas.l_k2 = v;
            } else if (k == "wk2") { def.mosfet_bin_deltas.w_k2 = v;
            } else if (k == "pk2") { def.mosfet_bin_deltas.p_k2 = v;
            } else if (k == "lvsat") { def.mosfet_bin_deltas.l_vsat = v;
            } else if (k == "wvsat") { def.mosfet_bin_deltas.w_vsat = v;
            } else if (k == "pvsat") { def.mosfet_bin_deltas.p_vsat = v;
            } else if (k == "lrdsw") { def.mosfet_bin_deltas.l_rdsw = v;
            } else if (k == "wrdsw") { def.mosfet_bin_deltas.w_rdsw = v;
            } else if (k == "prdsw") { def.mosfet_bin_deltas.p_rdsw = v;
            } else if (k == "lpclm") { def.mosfet_bin_deltas.l_pclm = v;
            } else if (k == "wpclm") { def.mosfet_bin_deltas.w_pclm = v;
            } else if (k == "ppclm") { def.mosfet_bin_deltas.p_pclm = v;
            } else if (k == "leta0") { def.mosfet_bin_deltas.l_eta0 = v;
            } else if (k == "weta0") { def.mosfet_bin_deltas.w_eta0 = v;
            } else if (k == "peta0") { def.mosfet_bin_deltas.p_eta0 = v;
            } else if (k == "lvoff") { def.mosfet_bin_deltas.l_voff = v;
            } else if (k == "wvoff") { def.mosfet_bin_deltas.w_voff = v;
            } else if (k == "pvoff") { def.mosfet_bin_deltas.p_voff = v;
            } else if (k == "lnfactor") { def.mosfet_bin_deltas.l_nfactor = v;
            } else if (k == "wnfactor") { def.mosfet_bin_deltas.w_nfactor = v;
            } else if (k == "pnfactor") { def.mosfet_bin_deltas.p_nfactor = v;
            } else if (k == "lua") { def.mosfet_bin_deltas.l_ua = v;
            } else if (k == "wua") { def.mosfet_bin_deltas.w_ua = v;
            } else if (k == "pua") { def.mosfet_bin_deltas.p_ua = v;
            } else if (k == "lub") { def.mosfet_bin_deltas.l_ub = v;
            } else if (k == "wub") { def.mosfet_bin_deltas.w_ub = v;
            } else if (k == "pub") { def.mosfet_bin_deltas.p_ub = v;
            } else if (k == "luc") { def.mosfet_bin_deltas.l_uc = v;
            } else if (k == "wuc") { def.mosfet_bin_deltas.w_uc = v;
            } else if (k == "puc") { def.mosfet_bin_deltas.p_uc = v;
            } else if (k == "version" || k == "vgs_max" || k == "vds_max" || k == "vgd_max" ||
                       k == "vgb_max" || k == "vbs_max" || k == "vbd_max" || k == "id_max" ||
                       k == "pd_max" || k == "rth0" || k == "cth0") {
                /* Accept BSIM3/BSIM4 version metadata stamp and ngspice SOA/thermal rating metadata. */
            } else if (is_l1236 && [&]() -> bool {
                /* Standard SPICE3f5 Level 1/2/3/6 auxiliary vendor model parameters. */
                static const std::unordered_set<std::string_view> kL123Params = {
                    "nsub", "nch", "nfs", "tpg", "xj", "rsh", "cj", "cjsw", "mj", "mjsw", "pb", "pbsw",
                    "fc", "kf", "af", "tnom", "tref", "ucrit", "uexp", "utra", "neff", "nss",
                    "rg", "rb", "rds", "cbd", "cbs", "cgbo", "cgdo", "cgso", "jsw", "n",
                    "tt", "bv", "ibv", "l", "w", "ad", "as", "pd", "ps", "nrd", "nrs",
                    "xl", "xw", "del", "delvto", "mulu0", "tlev", "tlevc", "eg", "xti",
                    "bex", "tcv", "fex", "nlev", "gdsnoi", "vfb", "m", "scale", "alphanint", "alphanoxt"
                };
                return kL123Params.find(k) != kL123Params.end();
            }()) {
                /* Accepted canonical SPICE3f5 Level 1/2/3 parameter. */
            } else if (is_bsim_foundry && [&]() -> bool {
                /* Canonical Berkeley BSIM3v3.3 & BSIM4.5/4.8 parameter set (used by SKY130 & GF180MCU). */
                static const std::unordered_set<std::string_view> kBsimParams = {
                    "mobmod", "capmod", "igcmod", "igbmod", "igmod", "geomod", "rgeomod", "diomod", "rdsmod",
                    "rbodymod", "rgatemod", "permod", "acnqsmod", "trnqsmod", "nqsmod", "paramchk", "tnoimod",
                    "fnoi", "tnoi", "noimod", "wpemod", "tempmod", "cvchargemod", "mtrlmod", "mtrlcompatmod",
                    "toxp", "toxm", "dtox", "eot", "vddeot", "tempeot", "leffeot", "weffeot", "ados", "bdos",
                    "phig", "easub", "ni0sub", "bg0sub", "tbgasub", "tbgbsub", "epsrox", "epsrgate", "epsrsub",
                    "epsrsi", "tbox", "tsi", "wint", "lint", "lintnoi", "minr", "vfbflag", "ckappa", "wmlt",
                    "lmlt", "hdif", "ldif", "acm", "calcacm", "sfvtflag", "sc", "sca", "scb", "scc", "capop",
                    "cjgate", "cjswgate", "agisl", "bgisl", "cgisl", "egisl", "igcmod", "igbmod",
                    "ll", "wl", "lln", "wln", "lw", "ww", "lwn", "wwn", "lwl", "wwl", "xl", "xw",
                    "dlc", "dwc", "dlcig", "dlcigd", "llc", "lwc", "lwlc", "wlc", "wwc", "wwlc",
                    "vfb", "vfbcv", "cit", "cdsc", "cdscd", "cdscb", "dvt0", "dvt1", "dvt2",
                    "dvt0w", "dvt1w", "dvt2w", "dsub", "minv", "minvcv", "voffl", "voffcvl",
                    "dvtp0", "dvtp1", "dvtp2", "dvtp3", "dvtp4", "dvtp5", "lpe0", "lpeb", "xj",
                    "ngate", "ndep", "nsd", "nsub", "nch", "phin", "k3", "k3b", "w0", "nlx",
                    "a0", "ags", "a1", "a2", "b0", "b1", "keta", "dwg", "dwb", "prwg", "prwb", "wr",
                    "rdw", "rsw", "rdwmin", "rswmin", "rdswmin", "pdibl1", "pdibl2", "pdiblb", "drout",
                    "pvag", "pscbe1", "pscbe2", "fprout", "pdits", "pditsd", "pditsl", "rsh", "rshg",
                    "cj", "cjs", "cjd", "cjsw", "cjsws", "cjswd", "cjswg", "cjswgs", "cjswgd",
                    "mj", "mjs", "mjd", "mjsw", "mjsws", "mjswd", "mjswg", "mjswgs", "mjswgd",
                    "pb", "pbs", "pbd", "pbsw", "pbsws", "pbswd", "pbswg", "pbswgs", "pbswgd",
                    "xpart", "cf", "cgsl", "cgdl", "ckappas", "ckappad", "clc", "cle", "noff",
                    "voffcv", "acde", "moin", "kt1", "kt1l", "kt2", "ute", "ua1", "ub1", "uc1",
                    "ud", "ud1", "eu", "ucs", "ucste", "prt", "at", "tnom", "tref", "noia", "noib", "noic",
                    "em", "ef", "kf", "af", "tnoia", "tnoib", "rnoia", "rnoib", "ntnoi",
                    "alpha0", "alpha1", "beta0", "agidl", "bgidl", "cgidl", "egidl", "fgidl", "kgidl", "rgidl",
                    "agisl", "bgisl", "cgisl", "egisl", "fgisl", "kgisl", "rgisl",
                    "aigc", "bigc", "cigc", "aigsd", "bigsd", "cigsd", "aigs", "bigs", "cigs",
                    "aigd", "bigd", "cigd", "aigbacc", "bigbacc", "cigbacc", "nigbacc",
                    "aigbinv", "bigbinv", "cigbinv", "eigbinv", "nigbinv", "nigc", "poxedge",
                    "pigcd", "ntox", "xrcrg1", "xrcrg2", "ngcon", "gbmin", "rbpb", "rbpd", "rbps",
                    "rbdb", "rbsb", "rbpbx0", "rbpbxl", "rbpbxw", "rbpbxnf", "rbpby0", "rbpbyl",
                    "rbpbyw", "rbpbynf", "rbsbx0", "rbsby0", "rbdbx0", "rbdby0", "rbsdbxl",
                    "rbsdbxw", "rbsdbxnf", "rbsdbyl", "rbsdbyw", "rbsdbynf",
                    "jsws", "jswd", "jswgs", "jswgd", "njs", "njd", "ijthsfwd", "ijthdfwd",
                    "ijthsrev", "ijthdrev", "bvs", "bvd", "xjbvs", "xjbvd", "jtss", "jtsd",
                    "jtssws", "jtsswd", "jtsswgs", "jtsswgd", "njts", "njtsd", "njtssw", "njtsswd",
                    "njtsswg", "njtsswgd", "xtss", "xtsd", "xtssws", "xtsswd", "xtsswgs", "xtsswgd",
                    "tnjts", "tnjtsd", "tnjtssw", "tnjtsswd", "tnjtsswg", "tnjtsswgd",
                    "vtss", "vtsd", "vtssws", "vtsswd", "vtsswgs", "vtsswgd", "xtis", "xtid",
                    "dmcg", "dmci", "dmdg", "dmcgt", "dwj", "xgw", "xgl", "saref", "sbref", "wlod",
                    "ku0", "kvsat", "kvth0", "tku0", "llodku0", "wlodku0", "llodvth", "wlodvth",
                    "stk2", "lodk2", "steta0", "lodeta0", "web", "wec", "kvth0we", "k2we", "ku0we",
                    "scref", "vbm", "xt", "vtl", "lc", "xn", "vfbsdoff", "tvfbsdoff", "tvoff",
                    "min", "vth0", "u0", "k1", "k2", "ua", "ub", "uc", "vsat", "rdsw", "pclm",
                    "eta0", "voff", "nfactor", "delta", "etab", "lambda", "tcj",
                    "tcjsw", "tcjswg", "tpb", "tpbsw", "tpbswg", "jtwe", "npeak", "gamma1", "gamma2",
                    "vbx", "elm", "cgbo", "cgdo", "cgso", "cgd0", "cgs0", "cgb0",
                    "pdiblc1", "pdiblc2", "pdiblcb", "toxref", "toxe", "ketac",
                    "teta0", "tnfactor", "fnoimod", "vdd", "js", "jsw", "jss", "jsd",
                    "nj", "xti", "version", "binunit", "nf", "nrd", "nrs", "delvto", "mulu0",
                    "tlev", "tlevc", "l", "w",
                    /* BSIM1 (LEVEL=4) & BSIM2 (LEVEL=5) canonical Berkeley parameters */
                    "temp", "dl", "dw", "dell", "wdf", "eta", "mu0", "muz", "mus", "u1",
                    "x2e", "x3e", "x2mz", "x2ms", "x3ms", "x2u0", "x2u1", "x3u1", "n0", "nb", "nd",
                    "mu0b", "mus0", "musb", "mu20", "mu2b", "mu2g", "mu30", "mu3b", "mu3g",
                    "mu40", "mu4b", "mu4g", "ua0", "uab", "ub0", "ubb", "u10", "u1b", "u1d",
                    "ai0", "aib", "bi0", "bib", "vbb", "vgg", "vghigh", "vglow",
                    "vof0", "vofb", "vofd",
                    /* BSIM3SOI PD/FD/DD (LEVEL=10/55/56/57) canonical Berkeley parameters */
                    "soimod", "shmod", "rbody", "rbsh", "rhalo", "abp", "adice0", "aii", "asd",
                    "bii", "cii", "csdesw", "delp", "dii", "dvbd0", "dvbd1", "edl",
                    "isbjt", "isdif", "isrec", "istun", "kb1", "kb3", "kbjt1", "mxc",
                    "ndiode", "ntun", "vbsa", "xbjt", "xdif", "xrec", "xtun",
                    "aely", "ahli", "beta1", "beta2", "esatii", "ketas", "lbjt0", "ln",
                    "nbjt", "ndif", "nrecf0", "nrecr0", "ntrecf", "ntrecr", "vabjt",
                    "vdsatii0", "vrec0", "frbody", "k1b", "k2b", "dk2b", "agbcp", "aebcp",
                    "nbc", "nseg", "pdbcp", "psbcp", "vbsusr", "tnodeout", "bjtoff",
                    "dtoxcv", "rth0", "cth0", "phi", "tt", "ngidl",
                    "wth0", "k1w1", "k1w2", "fbjtii", "sii0", "sii1", "sii2", "siid",
                    "dwbc", "tii", "lii", "ebg", "vgb1", "vgb2", "voxh", "deltavox",
                    "vtun0", "vevb", "vecb", "ldif0", "cgeo", "dlcb", "dlbg", "fbody",
                    "csdmin", "vsdfb", "vsdth", "delvt", "ckappa", "noif",
                    "llc", "lwc", "lwlc", "wlc", "wwc", "wwlc",
                    "lmin", "lmax", "wmin", "wmax",
                    "nofffd", "vofffd", "moinfd",
                    "vbs0pd", "vbs0fd", "alphagb1", "alphagb2", "betagb1", "betagb2",
                    "toxqm", "w0flk", "gidlmod"
                };
                if (kBsimParams.find(k) != kBsimParams.end()) return true;
                if (k.size() > 2u && (k[0] == 'l' || k[0] == 'w' || k[0] == 'p')) {
                    if (kBsimParams.find(std::string_view(k).substr(1u)) != kBsimParams.end()) return true;
                }
                return false;
            }()) {
                /* Accepted canonical BSIM1/2/3v3/3SOI/4.5 foundry parameter. */
            } else if (is_mapped_compact && [&]() -> bool {
                /* Mapped compact MOSFET models (BSIM6/PSP102/PSP103/PSP1031/BSIMCMG/EKV26/EKV3/B4SOI/L_UTSOI).
                 * Approximation maps into built-in BSIM4; use .OSDI for exact foundry model evaluation. */
                static const std::unordered_set<std::string_view> kMappedCompactParams = {
                    /* Common / BSIM6 (77) */
                    "type", "devtype", "gmin", "version", "sa", "sb", "sd", "covmod", "cfrcoeff",
                    "etamob", "etaqm", "qm0", "qmfactor", "pqm", "ngcon", "nc0sub", "dvtshift",
                    "rnoic", "tnoic", "jtweff", "k2l", "k2lexp", "k2w", "k2wexp", "kt1exp",
                    "kuo", "kvtho", "laigc", "lat", "llong", "lpsat", "lua1", "lute",
                    "agidll", "agidlw", "agisll", "agislw", "aigcl", "aigcw", "aigdl", "aigdw",
                    "aigsl", "aigsw", "alpha0l", "alpha0lexp", "atl", "cdscbl", "cdscblexp",
                    "cdscdl", "cdscdlexp", "cgidl", "cgisl", "deltal", "deltalexp", "etabexp",
                    "eul", "eulexp", "euw", "euwexp", "euwl", "fproutl", "fproutlexp", "igt", "iit",
                    "ndepcv", "ndepcvl1", "ndepcvl2", "ndepcvlexp1", "ndepcvlexp2",
                    "ndepcvw", "ndepcvwexp", "ndepcvwl", "ndepcvwlexp",
                    "ndepl1", "ndepl2", "ndeplexp1", "ndeplexp2", "ndepw", "ndepwexp", "ndepwl", "ndepwlexp",
                    "nfactorl", "nfactorlexp", "nfactorw", "nfactorwexp", "nfactorwl",
                    "pclmcv", "pclmcvl", "pclmcvlexp", "pclmg", "pclmgcv", "pclml", "pclmlexp",
                    "pdiblc", "pdiblcl", "pdiblclexp", "pigcdl", "ppsat", "pptwg",
                    "prwbl", "prwblexp", "psat", "psatb", "psatl", "psatlexp", "psatx",
                    "ptwg", "ptwgl", "ptwglexp", "ptwgt", "ptwgtl", "rbpd0", "rbpdl", "rbpdnf", "rbpdw",
                    "rbps0", "rbpsl", "rbpsnf", "rbpsw", "rdswl", "rdswlexp", "rdwl", "rdwlexp",
                    "rswl", "rswlexp", "tdelta", "u0l", "u0lexp", "ua1l", "ual", "ualexp", "uaw", "uawexp", "uawl",
                    "ucl", "uclexp", "ucw", "ucwexp", "ud1l", "udl", "udlexp", "utel",
                    "vfbcvl", "vfbcvlexp", "vfbcvw", "vfbcvwexp", "vfbcvwl", "vfbcvwlexp",
                    "vsatcv", "vsatcvl", "vsatcvlexp", "vsatcvw", "vsatcvwexp",
                    "vsatl", "vsatlexp", "vsatw", "vsatwexp", "wdvtp0", "wdvtp1", "wpsat", "wptwg", "wwide",
                    /* BSIMCMG (107/108/110/111) */
                    "bulkmod", "cfd", "cfs", "cgbl", "cgeomod", "coremod", "deltavsat", "deltaw", "deltawcv",
                    "dlbin", "eotacc", "eotbox", "epsrsp", "fpitch", "hfin", "iimod", "k1rsce", "ksativ",
                    "lcdscd", "lcdscdr", "mexp", "nbody", "rshd", "rshs", "sdterm", "tfin", "tgidl", "tmexp",
                    "toxg", "up", "utl", "vasat", "vasatcv", "vsat1",
                    "bg0sub", "dlcigs", "easub", "eot", "epsrsub", "nfinmax", "nfinmin", "ni0sub", "phig",
                    "tbgasub", "tbgbsub", "toxp", "lrdsw", "lvsat", "l", "w", "ld", "wd", "etabox",
                    /* B4SOI (70/70450/70470) */
                    "alphagb1", "alphagb2", "betagb1", "betagb2", "cigsd", "gidlmod", "toxqm", "w0flk",
                    /* PSP102/PSP103 (102/103/1031) */
                    "a1l", "a1o", "a1w", "a2o", "a3l", "a3o", "a3w", "a4l", "a4o", "a4w",
                    "agidldw", "agidlw", "alp1l1", "alp1l2", "alp1lexp", "alp1w",
                    "alp2l1", "alp2l2", "alp2lexp", "alp2w", "alpl", "alplexp", "alpw",
                    "axl", "axo", "betw1", "betw2", "bgidldo", "bgidlo",
                    "cbbtbot", "cbbtbotd", "cbbtgat", "cbbtgatd", "cbbtsti", "cbbtstid",
                    "cfbo", "cfl", "cflexp", "cfrdw", "cfrw", "cfw", "cgbovl", "cgidldo", "cgidlo", "chibo",
                    "cjorbot", "cjorbotd", "cjorgat", "cjorgatd", "cjorsti", "cjorstid",
                    "csl", "cslexp", "cslw", "cso", "csrhbot", "csrhbotd", "csrhgat", "csrhgatd", "csrhsti", "csrhstid",
                    "csw", "ctatbot", "ctatbotd", "ctatgat", "ctatgatd", "ctatsti", "ctatstid",
                    "ctl", "ctlexp", "ctlw", "cto", "ctw",
                    "delvtacl", "delvtaclexp", "delvtaclw", "delvtaco", "delvtacw",
                    "dlq", "dlsil", "dnsubo", "dphibl", "dphiblexp", "dphiblw", "dphibo", "dphibw",
                    "dta", "dvsbnudo", "dwq", "epsroxo",
                    "facneffacl", "facneffaclw", "facneffaco", "facneffacw",
                    "fbbtrbot", "fbbtrbotd", "fbbtrgat", "fbbtrgatd", "fbbtrsti", "fbbtrstid",
                    "fbet1", "fbet1w", "fbet2", "fetao", "fjunq", "fjunqd", "fnto", "fol1", "fol2",
                    "gc2o", "gc3o", "gcoo", "gfacnudl", "gfacnudlexp", "gfacnudlw", "gfacnudo", "gfacnudw",
                    "idsatrbot", "idsatrbotd", "idsatrgat", "idsatrgatd", "idsatrsti", "idsatrstid",
                    "iginvlw", "igovdw", "igovw", "imax", "lap", "lov", "lovd",
                    "lp1", "lp1w", "lp2", "lpck", "lpckw", "lvarl", "lvaro", "lvarw",
                    "mefftatbot", "mefftatbotd", "mefftatgat", "mefftatgatd", "mefftatsti", "mefftatstid",
                    "mueo", "muew", "nfalw", "nfblw", "nfclw", "novdo", "novo", "npck", "npckw",
                    "npl", "npo", "nslpo", "nsubo", "nsubw",
                    "pbot", "pbotd", "pbrbot", "pbrbotd", "pbrgat", "pbrgatd", "pbrsti", "pbrstid",
                    "pgat", "pgatd", "phigbot", "phigbotd", "phiggat", "phiggatd", "phigsti", "phigstid",
                    "psti", "pstid", "qmc", "rbulko", "rgo", "rint", "rjundo", "rjunso",
                    "rsbo", "rsgo", "rsw1", "rsw2", "rvpoly", "rwello",
                    "sta2o", "stbetl", "stbetlw", "stbeto", "stbetw", "stbgidldo", "stbgidlo", "stcso",
                    "stfbbtbot", "stfbbtbotd", "stfbbtgat", "stfbbtgatd", "stfbbtsti", "stfbbtstid",
                    "stigo", "stmueo", "strso", "stthemuo",
                    "stthesatl", "stthesatlw", "stthesato", "stthesatw",
                    "stvfbl", "stvfblw", "stvfbo", "stvfbw", "stxcoro",
                    "swgeo", "swgidl", "swigate", "swimpact", "swjunasym", "swjuncap", "swjunexp",
                    "themuo", "thesatbo", "thesatgo", "thesatl", "thesatlexp", "thesatlw", "thesato", "thesatw",
                    "toxo", "toxovdo", "toxovo", "tr", "trj", "uo",
                    "vbirbot", "vbirbotd", "vbirgat", "vbirgatd", "vbirsti", "vbirstid",
                    "vbrbot", "vbrbotd", "vbrgat", "vbrgatd", "vbrsti", "vbrstid",
                    "vfbl", "vfblw", "vfbo", "vfbw", "vjunref", "vjunrefd", "vnsubo", "vpo", "vsbnudo",
                    "wbet", "wot", "wseg", "wsegp", "wvarl", "wvaro", "wvarw",
                    "xcorl", "xcorlw", "xcoro", "xcorw",
                    "xjungat", "xjungatd", "xjunsti", "xjunstid",
                    /* EKV (44/260/301) common keys */
                    "cox", "xk", "if0", "ispec", "q0", "theta", "ucrit", "lambda", "vp", "gamma", "phi", "vto",
                    "sign", "tg", "scale", "gammag", "aqma", "aqmi", "phif", "e0", "e1", "zc", "thc", "ddits",
                    "avto", "akp", "agamma", "aclm", "wdl", "ldw", "leta0", "leta", "leta2", "weta", "ncs",
                    "etad", "sigmad", "lr", "qlr", "nlr", "flr", "qwr", "nwr", "bex", "cjf", "eb", "gammaov",
                    "href", "kg", "kjf", "lovig", "rlx", "tcv", "tcvl", "tcvw", "tcvwl", "te0ex", "te1ex",
                    "teta", "tlambda", "ucex", "vfbov", "xb", "kp",
                    /* L_UTSOI (10240) common keys */
                    "agidlo", "alp1lexp2", "alpbo", "alpl1", "alpl2", "alplexp2", "axl2", "axlexp2",
                    "betnbo", "cfdlbo", "cfdll", "cfdlw", "cfdo", "cfrdo", "cfro", "cgbovo", "cicfo",
                    "cico", "covdlbo", "covdlo", "covdlw", "csbio", "csdbpo", "csdo", "csfio", "csthrbo",
                    "csthro", "ctho", "dgidldl", "dgidll", "dgidlo", "dvfbovo", "efo", "fifw", "fnovinvdw",
                    "fnovinvw", "fntexcl", "fntexclexp", "ftho", "gc2cho", "gc2ovacco", "gc2ovinvo",
                    "gc3cho", "gc3ovacco", "gc3ovinvo", "gcdovl", "gcovinvfno", "gcvdovo", "igovaccdw",
                    "igovaccw", "igovinvdw", "igovinvw", "lkuo", "lkvtho", "lambtho", "lodetao", "ncho",
                    "nfaw", "nfebo", "nfeo", "niginvo", "nsdaco", "nsddco", "pkuo", "pkvtho", "pncew",
                    "pscebo", "pscedlbo", "pscel", "pscelexp", "pscew", "rsigo", "rthl", "rthlw", "rtho",
                    "rthw", "stcfl", "stcsl", "stcslw", "stcsw", "stetao", "stigfno", "stralpha", "strdcfl",
                    "strdvfbo", "strlambda", "strruo", "strrvsat", "strtho", "strtruo", "strwdvfbo",
                    "stthecso", "swign", "swscale", "swshe", "swstress", "swsubdep", "tboxo", "thecso",
                    "thersgo", "tmax", "toxeo", "toxpo", "tsio", "vfbbo", "vfbl2", "vfblbo", "vfblexp",
                    "vfblexp2", "vpgo", "wkuo", "wkvtho", "xcorbo", "xcorlexp", "xgeo"
                };
                if (kMappedCompactParams.find(k) != kMappedCompactParams.end()) return true;
                if (k.size() > 2u && (k[0] == 'l' || k[0] == 'w' || k[0] == 'p')) {
                    if (kMappedCompactParams.find(std::string_view(k).substr(1u)) != kMappedCompactParams.end()) return true;
                }
                return false;
            }()) {
                /* Accepted mapped compact-model parameter. */
            } else {
                return line_err(
                    line_no, StatusCode::InvalidArgument,
                    "unsupported MOSFET .MODEL parameter '" + k + "'");
            }
        }
        if (is_l1236 && u0_explicit && !kp_explicit && def.mosfet_template.tox_m > 0.0) {
            constexpr double kEpsOxSi = 3.9 * 8.8541878128e-12;
            def.mosfet_template.kp_a_per_v2 = def.mosfet_template.u0_m2_per_vs * (kEpsOxSi / def.mosfet_template.tox_m);
        }
        if (!vth_explicit && (def.mosfet_template.level == 49 || def.mosfet_template.level == 54)) {
            def.mosfet_template.vth0_volts = def.mosfet_template.is_pmos ? -0.4 : 0.4;
        }
        state.register_model(model_name, std::move(def));
        return Diagnostic::success();
    }

    if (type_low == "npn" || type_low == "pnp" || type_low == "lpnp") {
        ModelDef def{};
        def.kind = ModelDef::Kind::Bjt;
        def.bjt_template.is_pnp = (type_low == "pnp" || type_low == "lpnp");
        int prescan_level = 1;
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq != std::string::npos && to_lower(kv.substr(0, eq)) == "level") {
                double lv = 1.0;
                if (eval_value(line_no, kv.substr(eq + 1u), params, lv).ok()) {
                    prescan_level = static_cast<int>(std::llround(lv));
                }
            }
        }
        const bool is_vbic = (prescan_level == 4 || prescan_level == 9 || prescan_level == 11 ||
                              prescan_level == 12 || prescan_level == 13);
        const bool is_fbh_hbt = (prescan_level == 23);
        const bool is_hicum_mextram = (prescan_level == 230 || prescan_level == 231 ||
                                       prescan_level == 232 || prescan_level == 234 ||
                                       prescan_level == 504);
        bool has_is = false;
        bool has_ibei = false;
        bool has_bf = false;
        bool has_br = false;
        bool has_rc = false;
        bool has_rb = false;
        bool has_cje = false;
        bool has_cjc = false;
        bool has_cjs = false;
        bool has_tf = false;
        bool has_nf = false;
        double ibei = 0.0;
        double ibeis = 0.0;
        double ibci = 0.0;
        double c10_val = 0.0;
        double is_s_val = 0.0;
        double rcx = 0.0;
        double rci = 0.0;
        double rbi0_val = 0.0;
        double rci0_val = 0.0;
        double rbx = 0.0;
        double rbi = 0.0;
        double rbc_val = 0.0;
        double rbv_val = 0.0;
        double rcc_val = 0.0;
        double rcv_val = 0.0;
        double cjei0_val = 0.0;
        double cjep0_val = 0.0;
        double cjci0_val = 0.0;
        double cjcx0_val = 0.0;
        double cjs0_val = 0.0;
        double mcf_val = 0.0;
        double mbei_val = 0.0;
        double t0_val = 0.0;
        double taub_val = 0.0;
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL " + type_tok);
            }
            const std::string k = to_lower(kv.substr(0, eq));
            if ((k == "version" || k == "vers") && (is_vbic || is_hicum_mextram)) {
                continue; /* Accept dotted compact-model version tags like version=2.34. */
            }
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "is") { def.bjt_template.is_amps = v; has_is = true; }
            else if (k == "c10") c10_val = v;
            else if (k == "is_s") is_s_val = v;
            else if (k == "bf") { def.bjt_template.bf = v; has_bf = true; }
            else if (k == "br") { def.bjt_template.br = v; has_br = true; }
            else if (k == "nf") { def.bjt_template.nf = v; has_nf = true; }
            else if (k == "nr") def.bjt_template.nr = v;
            else if (k == "vaf" || k == "va" || k == "vef") def.bjt_template.vaf_volts = v;
            else if (k == "var" || k == "ver") def.bjt_template.var_volts = v;
            else if (k == "ikf") def.bjt_template.ikf_amps = v;
            else if (k == "ikr") def.bjt_template.ikr_amps = v;
            else if (k == "ise" || k == "iben") def.bjt_template.ise_amps = v;
            else if (k == "ne" || k == "nen") def.bjt_template.ne = v;
            else if (k == "isc" || k == "ibcn") def.bjt_template.isc_amps = v;
            else if (k == "nc" || k == "ncn") def.bjt_template.nc = v;
            else if (k == "ibei") { ibei = v; has_ibei = true; }
            else if (k == "ibeis") ibeis = v;
            else if (k == "ibci") ibci = v;
            else if (k == "rb") { def.bjt_template.rb_ohms = v; has_rb = true; }
            else if (k == "rbx") rbx = v;
            else if (k == "rbi") rbi = v;
            else if (k == "rbi0") rbi0_val = v;
            else if (k == "rbc") rbc_val = v;
            else if (k == "rbv") rbv_val = v;
            else if (k == "rbm") def.bjt_template.rbm_ohms = v;
            else if (k == "irb") def.bjt_template.irb_amps = v;
            else if (k == "rc") { def.bjt_template.rc_ohms = v; has_rc = true; }
            else if (k == "rcx") rcx = v;
            else if (k == "rci") rci = v;
            else if (k == "rci0") rci0_val = v;
            else if (k == "rcc") rcc_val = v;
            else if (k == "rcv") rcv_val = v;
            else if (k == "re") def.bjt_template.re_ohms = v;
            else if (k == "cje") { def.bjt_template.cje_farads = v; has_cje = true; }
            else if (k == "cjei0") cjei0_val = v;
            else if (k == "cjep0") cjep0_val = v;
            else if (k == "vje" || k == "pe" || (is_hicum_mextram && (k == "vdei" || k == "vde"))) def.bjt_template.vje_volts = v;
            else if (k == "mje" || k == "me" || (is_hicum_mextram && k == "zei")) def.bjt_template.mje = v;
            else if (k == "tf") { def.bjt_template.tf_s = v; has_tf = true; }
            else if (k == "t0") t0_val = v;
            else if (k == "taub") taub_val = v;
            else if (k == "xtf") def.bjt_template.xtf = v;
            else if (k == "vtf") def.bjt_template.vtf_volts = v;
            else if (k == "itf") def.bjt_template.itf_amps = v;
            else if (k == "ptf") { /* Excess phase at fT (deg); accepted canonical Gummel-Poon parameter. */ }
            else if (k == "cjc") { def.bjt_template.cjc_farads = v; has_cjc = true; }
            else if (k == "cjci0") cjci0_val = v;
            else if (k == "cjcx0") cjcx0_val = v;
            else if (k == "vjc" || k == "pc" || (is_hicum_mextram && (k == "vdci" || k == "vdc"))) def.bjt_template.vjc_volts = v;
            else if (k == "mjc" || k == "mc" || (is_hicum_mextram && k == "zci")) def.bjt_template.mjc = v;
            else if (k == "xcjc") def.bjt_template.xcjc = v;
            else if (k == "cjs" || k == "ccs" || k == "cjcp") { def.bjt_template.cjs_farads = v; has_cjs = true; }
            else if (k == "cjs0") cjs0_val = v;
            else if (k == "vjs" || k == "ps" || (is_hicum_mextram && k == "vds")) def.bjt_template.vjs_volts = v;
            else if (k == "mjs" || k == "ms" || (is_hicum_mextram && k == "zs")) def.bjt_template.mjs = v;
            else if (k == "mcf") mcf_val = v;
            else if (k == "mbei") mbei_val = v;
            else if (k == "tr") def.bjt_template.tr_s = v;
            else if (k == "fc") def.bjt_template.fc = v;
            else if (k == "eg") def.bjt_template.eg_ev = v;
            else if (k == "xti") def.bjt_template.xti = v;
            else if (k == "xtb") def.bjt_template.xtb = v;
            else if (k == "tnom" || k == "tref") def.bjt_template.tnom_c = v;
            else if (k == "kf" || k == "kfn") def.bjt_template.kf = v;
            else if (k == "af" || k == "afn") def.bjt_template.af = v;
            else if (k == "level") {
                const int lvl = static_cast<int>(std::llround(v));
                if (lvl != 1 && lvl != 2 && lvl != 4 && lvl != 9 && lvl != 11 && lvl != 12 && lvl != 13 &&
                    lvl != 23 && lvl != 230 && lvl != 231 && lvl != 232 && lvl != 234 && lvl != 504) {
                    return line_err(
                        line_no, StatusCode::InvalidArgument,
                        "unsupported BJT .MODEL level (supported built-in: LEVEL=1/2 Gummel-Poon, 4/9/11/12/13 VBIC mapping, 23 FBH HBT mapping, 230/231/232/234/504 HICUM/MEXTRAM mapping; use OSDI for others)");
                }
            }
            else if (k == "iss" || k == "ns" || k == "nkf" || k == "nk" || k == "csub" ||
                     k == "tbf1" || k == "tbf2" || k == "tbr1" || k == "tbr2" ||
                     k == "tikf1" || k == "tikf2" || k == "tikr1" || k == "tikr2" ||
                     k == "tirb1" || k == "tirb2" || k == "tnc1" || k == "tnc2" ||
                     k == "tne1" || k == "tne2" || k == "tnf1" || k == "tnf2" ||
                     k == "tnr1" || k == "tnr2" || k == "trb1" || k == "trb2" ||
                     k == "trc1" || k == "trc2" || k == "tre1" || k == "tre2" ||
                     k == "trm1" || k == "trm2" || k == "tvaf1" || k == "tvaf2" ||
                     k == "tvar1" || k == "tvar2" || k == "ctc" || k == "cte" || k == "cts" ||
                     k == "tvje" || k == "tvjc" || k == "tvjs" || k == "titf1" || k == "titf2" ||
                     k == "ttf1" || k == "ttf2" || k == "ttr1" || k == "ttr2" ||
                     k == "tmje1" || k == "tmje2" || k == "tmjc1" || k == "tmjc2" ||
                     k == "tmjs1" || k == "tmjs2" || k == "tlev" || k == "tlevc" ||
                     k == "vceo" || k == "icrating" || k == "vbe_max" || k == "vbc_max" ||
                     k == "vce_max" || k == "ic_max" || k == "pd_max" || k == "rth0" || k == "cth0" ||
                     /* Canonical VBIC (LEVEL=4/9/11/12/13) parameters */
                     k == "rbp" || k == "rs" || k == "rth" || k == "cth" ||
                     k == "ibeip" || k == "ibenp" || k == "ibcip" || k == "ibcnp" ||
                     k == "isp" || k == "isrr" || k == "wsp" || k == "wbe" ||
                     k == "vo" || k == "gamm" || k == "hrcf" || k == "qco" || k == "qtf" || k == "qbm" ||
                     k == "avc1" || k == "avc2" || k == "ibbe" || k == "vbbe" || k == "nbbe" || k == "ebbe" ||
                     k == "tvbbe1" || k == "tvbbe2" || k == "tnbbe" ||
                     k == "nci" || k == "ncip" || k == "ncnp" || k == "nei" || k == "nfp" || k == "ikp" ||
                     k == "aje" || k == "ajc" || k == "ajs" || k == "cjep" || k == "cbeo" || k == "cbco" || k == "ccso" ||
                     k == "td" || k == "bfn" ||
                     k == "xrbi" || k == "xrci" || k == "xre" || k == "xrs" || k == "xvo" ||
                     k == "xrcx" || k == "xrbx" || k == "xrbp" || k == "xrb" || k == "xrc" ||
                     k == "xikf" || k == "xis" || k == "xisr" || k == "xii" || k == "xin" ||
                     k == "ea" || k == "eaie" || k == "eaic" || k == "eais" ||
                     k == "eane" || k == "eanc" || k == "eans" || k == "eap" || k == "dear" ||
                     k == "tnf" || k == "tavc" || k == "vrt" || k == "art" ||
                     k == "selft" || k == "vers" || k == "vrev" || k == "temp" || k == "dtemp") {
                /* Accepted canonical SPICE3f5/ngspice Gummel-Poon and VBIC auxiliary/temp/SOA parameter. */
            } else if (is_vbic && (k == "gmin" || k == "sw_noise" || k == "sw_et" || k == "cmin" ||
                                   k == "imax" || k == "minr" || k == "scale" || k == "version" ||
                                   k == "type" || k == "selft" || k == "ismin" || k == "ispmin" ||
                                   k == "rbpmin")) {
                /* Accepted VBIC 1.3 (LEVEL=11/12/13) control/convergence parameters. */
            } else if (is_fbh_hbt && [&]() -> bool {
                static const std::unordered_set<std::string_view> kFbhHbtParams = {
                    "ab", "afb", "afe", "ahc", "bvceo", "bvebo", "cmin", "cpb", "cpc", "cq", "cth",
                    "fb", "ffeb", "ffee", "j0", "jk", "jsc", "jse", "jsee", "jsf", "jsr",
                    "kb", "kbeta", "kc", "kfb", "kfe", "kjc", "lb", "lc", "le", "mc", "mjc", "mje",
                    "nc", "ne", "nee", "rb2", "rbbxx", "rbxx", "rci0", "rcxx", "rjk", "rth",
                    "tft", "thcs", "trx", "vces", "vg", "vgb", "vgbb", "vgc", "vgr", "vjc", "vje",
                    "xcjc", "xj0", "n", "l", "w", "gmin"
                };
                return kFbhHbtParams.find(k) != kFbhHbtParams.end();
            }()) {
                /* Accepted FBH HBT (LEVEL=23) mapped-approximation parameters (use OSDI for exact model). */
            } else if (is_hicum_mextram && [&]() -> bool {
                static const std::unordered_set<std::string_view> kHicumMextramParams = {
                    /* HICUM L0/L2 (LEVEL=230/231/232/234) */
                    "abet", "acbar", "ahc", "ahjei", "ajei", "ajep", "alb", "alces", "alfav", "alit",
                    "alqav", "alqf", "alrth", "alt0", "alvs", "c10", "cbcpar", "cbepar", "cfbe",
                    "cjci0", "cjcx0", "cjei0", "cjep0", "cjs0", "csu", "delck", "dt", "dt0h",
                    "f1vg", "f2vg", "favl", "fbcpar", "fbepar", "fcrbi", "fdqr0", "fgeo", "flcomp",
                    "flcono", "flnqs", "flsh", "fqi", "fthc", "gtfe", "hf0", "hfc", "hfe", "hjci",
                    "hjei", "ibcis", "ibcxs", "ibeis", "ibeps", "ibets", "icbar", "ich", "ireis",
                    "ireps", "iscs", "itss", "kt0", "latb", "latl", "mbci", "mbcx", "mbei", "mbep",
                    "mcf", "mrei", "mrep", "msc", "msf", "qavl", "qp0", "rbi0", "rci0", "rhjei",
                    "rsu", "t0", "tbhrec", "tbvl", "tef0", "thcs", "tsf", "tunode", "vcbar", "vces",
                    "vdci", "vdcx", "vdei", "vdep", "vds", "vgb", "vgc", "vge", "vgs", "vlim", "vpt",
                    "vptci", "vptcx", "vpts", "zci", "zcx", "zei", "zep", "zetabet", "zetaci",
                    "zetact", "zetacx", "zetahjei", "zetarbi", "zetarbx", "zetarcx", "zetare",
                    "zetarth", "zetavgbe", "zs",
                    /* MEXTRAM (LEVEL=504) */
                    "ab", "ac", "acbl", "ae", "aepi", "aex", "aqbo", "as", "asub", "avgeb", "axi",
                    "bri", "dais", "deg", "dta", "dvgbf", "dvgbr", "dvgte", "exavl", "exmod",
                    "exphi", "exsub", "ibf", "ibr", "icss", "ihc", "ik", "iks", "izeb", "kavl",
                    "mlf", "mtau", "mult", "nzeb", "rbc", "rbv", "rcbli", "rcblx", "rcc", "rcv",
                    "scrcv", "sfh", "taub", "taue", "taur", "tepi", "tvgeb", "vavl", "vdc", "vde",
                    "vgj", "vgzeb", "vlr", "wavl", "xcje", "xext", "xibi", "xp", "xrec",
                    "gmin", "sw_et", "sw_noise", "scale", "type", "cmin", "imax", "minr"
                };
                return kHicumMextramParams.find(k) != kHicumMextramParams.end();
            }()) {
                /* Accepted HICUM/MEXTRAM mapped-approximation foundry parameter (use OSDI for exact model). */
            }
            else {
                return line_err(
                    line_no, StatusCode::InvalidArgument,
                    "unsupported BJT .MODEL parameter '" + k + "'");
            }
        }
        if (!has_is) {
            if (c10_val > 0.0) def.bjt_template.is_amps = c10_val;
            else if (is_s_val > 0.0) def.bjt_template.is_amps = is_s_val;
        }
        if (!has_ibei && ibeis > 0.0) ibei = ibeis;
        if (!has_nf && is_hicum_mextram) {
            const double nf_map = (mcf_val > 0.0) ? mcf_val : mbei_val;
            if (nf_map > 0.0) def.bjt_template.nf = std::max(0.5, nf_map);
        }
        if (!has_cje && (cjei0_val + cjep0_val) > 0.0) def.bjt_template.cje_farads = cjei0_val + cjep0_val;
        if (!has_cjc && (cjci0_val + cjcx0_val) > 0.0) def.bjt_template.cjc_farads = cjci0_val + cjcx0_val;
        if (!has_cjs && cjs0_val > 0.0) def.bjt_template.cjs_farads = cjs0_val;
        if (!has_tf && (t0_val > 0.0 || taub_val > 0.0)) def.bjt_template.tf_s = (t0_val > 0.0) ? t0_val : taub_val;
        if (!has_bf && ibei > 0.0 && def.bjt_template.is_amps > 0.0) {
            const double ratio = def.bjt_template.is_amps / ibei;
            def.bjt_template.bf = is_hicum_mextram
                                      ? std::clamp(ratio, 10.0, 500.0)
                                      : std::clamp(ratio, 1.0, 1.0e5);
        }
        if (!has_br && ibci > 0.0 && def.bjt_template.is_amps > 0.0) {
            def.bjt_template.br = std::clamp(def.bjt_template.is_amps / ibci, 0.1, 1.0e4);
        }
        if (!has_rc) {
            const double rc_sum = rcx + ((rci > 0.0) ? rci : rci0_val) + rcc_val + rcv_val;
            if (rc_sum > 0.0) def.bjt_template.rc_ohms = rc_sum;
        }
        if (!has_rb) {
            const double rb_sum = rbx + ((rbi > 0.0) ? rbi : rbi0_val) + rbc_val + rbv_val;
            if (rb_sum > 0.0) def.bjt_template.rb_ohms = rb_sum;
        }
        def.bjt_template.bf = std::max(def.bjt_template.bf, 1.0e-3);
        def.bjt_template.is_amps = std::max(def.bjt_template.is_amps, 1.0e-30);
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    if (type_low == "njf" || type_low == "pjf") {
        ModelDef def{};
        def.kind = ModelDef::Kind::Jfet;
        def.jfet_template.is_pjf = (type_low == "pjf");
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL " + type_tok);
            }
            const std::string k = to_lower(kv.substr(0, eq));
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "vto" || k == "vt0") def.jfet_template.vto_volts = v;
            else if (k == "beta") def.jfet_template.beta_a_per_v2 = v;
            else if (k == "lambda") def.jfet_template.lambda_per_v = v;
            else if (k == "rd") def.jfet_template.rd_ohms = v;
            else if (k == "rs") def.jfet_template.rs_ohms = v;
            else if (k == "is") def.jfet_template.is_amps = v;
            else if (k == "n") def.jfet_template.n_emission = v;
            else if (k == "cgs") def.jfet_template.cgs_farads = v;
            else if (k == "cgd") def.jfet_template.cgd_farads = v;
            else if (k == "pb" || k == "vj") def.jfet_template.pb_volts = v;
            else if (k == "fc") def.jfet_template.fc = v;
            else if (k == "vtotc" || k == "tcv") def.jfet_template.vtotc_v_per_k = v;
            else if (k == "betatce") def.jfet_template.betatce_pct_per_k = v;
            else if (k == "tnom" || k == "tref") def.jfet_template.tnom_c = v;
            else if (k == "kf") def.jfet_template.kf = v;
            else if (k == "af") def.jfet_template.af = v;
            else if (k == "alpha" || k == "vk" || k == "m" || k == "isr" || k == "nr" ||
                     k == "b" || k == "level" || k == "xti" || k == "eg" || k == "bex" ||
                     k == "vds_max" || k == "vgs_max" || k == "vgd_max" || k == "id_max" || k == "pd_max" ||
                     k == "rth0" || k == "cth0" ||
                     k == "delta" || k == "theta" || k == "acgam" || k == "xi" || k == "z" ||
                     k == "vbi" || k == "p" || k == "q" || k == "lfgam" || k == "lfg1" || k == "lfg2" ||
                     k == "hfgam" || k == "hfg1" || k == "hfg2" || k == "mvst" || k == "mxi" ||
                     k == "ibd" || k == "vbd" || k == "taud" || k == "taug" || k == "ggd" || k == "ggs" ||
                     k == "d3" || k == "beta0" || k == "beta1" || k == "temp" || k == "dtemp" || k == "tc") {
                /* Standard SPICE3f5 / PSpice / Xyce Level-2 discrete JFET auxiliary model parameters. */
            } else {
                return line_err(
                    line_no, StatusCode::InvalidArgument,
                    "unsupported JFET .MODEL parameter '" + k + "'");
            }
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    if (type_low == "nigbt" || type_low == "pigbt" || type_low == "igbt") {
        ModelDef def{};
        def.kind = ModelDef::Kind::Igbt;
        def.igbt_template.is_pigbt = (type_low == "pigbt");
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL " + type_tok);
            }
            const std::string k = to_lower(kv.substr(0, eq));
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "vt" || k == "vto" || k == "vth") def.igbt_template.vt_volts = v;
            else if (k == "kp") def.igbt_template.kp_a_per_v2 = v;
            else if (k == "theta") def.igbt_template.theta_per_v = v;
            else if (k == "lambda") def.igbt_template.lambda_per_v = v;
            else if (k == "ksub" || k == "ksubthres") def.igbt_template.ksub_volts = v;
            else if (k == "vce_knee" || k == "vce0" || k == "vbi" || k == "vtd") def.igbt_template.vce_knee_volts = v;
            else if (k == "rc_on" || k == "rc" || k == "ron" || k == "rs") def.igbt_template.rc_on_ohms = v;
            else if (k == "beta_pnp" || k == "beta" || k == "bf") def.igbt_template.beta_pnp = v;
            else if (k == "tau" || k == "tauhl") def.igbt_template.tau_s = v;
            else if (k == "cgs" || k == "cies") def.igbt_template.cgs_farads = v;
            else if (k == "cgd" || k == "cres") def.igbt_template.cgd_farads = v;
            else if (k == "cce" || k == "coes") def.igbt_template.cce_farads = v;
            else if (k == "bv" || k == "bvces") def.igbt_template.bv_volts = v;
            else if (k == "tnom") def.igbt_template.tnom_c = v;
            else if (k == "area") def.igbt_template.area = v;
            else {
                return line_err(
                    line_no, StatusCode::InvalidArgument,
                    "unsupported IGBT .MODEL parameter '" + k + "'");
            }
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    if (type_low == "scr" || type_low == "triac" || type_low == "thyristor") {
        ModelDef def{};
        def.kind = ModelDef::Kind::Thyristor;
        def.thyristor_template.is_triac = (type_low == "triac");
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL " + type_tok);
            }
            const std::string k = to_lower(kv.substr(0, eq));
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "vtm" || k == "von" || k == "vf") def.thyristor_template.vtm_volts = v;
            else if (k == "rtm" || k == "ron" || k == "rs") def.thyristor_template.rtm_ohms = v;
            else if (k == "igt") def.thyristor_template.igt_amps = v;
            else if (k == "vgt") def.thyristor_template.vgt_volts = v;
            else if (k == "rgk" || k == "rg") def.thyristor_template.rgk_ohms = v;
            else if (k == "ih" || k == "ihold") def.thyristor_template.ih_amps = v;
            else if (k == "vbo" || k == "vdrm") def.thyristor_template.vbo_volts = v;
            else if (k == "vbr" || k == "vrrm") def.thyristor_template.vbr_volts = v;
            else if (k == "ton" || k == "tgt") def.thyristor_template.ton_s = v;
            else if (k == "toff" || k == "tq") def.thyristor_template.toff_s = v;
            else if (k == "cak" || k == "cjo" || k == "cj0") def.thyristor_template.cak_farads = v;
            else if (k == "tnom") def.thyristor_template.tnom_c = v;
            else if (k == "area") def.thyristor_template.area = v;
            else if (k == "m") def.thyristor_template.m_mult = v;
            else {
                return line_err(
                    line_no, StatusCode::InvalidArgument,
                    "unsupported SCR/TRIAC .MODEL parameter '" + k + "'");
            }
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    if (type_low == "urc") {
        ModelDef def{};
        def.kind = ModelDef::Kind::Urc;
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL URC");
            }
            const std::string k = to_lower(kv.substr(0, eq));
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "k") def.urc_params.k = v;
            else if (k == "fmax") def.urc_params.fmax_hz = v;
            else if (k == "rperl") def.urc_params.rperl = v;
            else if (k == "cperl") def.urc_params.cperl = v;
            else if (k == "isperl") def.urc_params.isperl = v;
            else if (k == "rsperl") def.urc_params.rsperl = v;
            else {
                return line_err(
                    line_no, StatusCode::InvalidArgument,
                    "unsupported URC .MODEL parameter '" + k + "'");
            }
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    if (type_low == "dig" || type_low == "ugate" || type_low == "utgate" ||
        type_low == "ueff" || type_low == "ugff" || type_low == "uio") {
        ModelDef def{};
        def.kind = ModelDef::Kind::XyceDig;
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL " + type_tok);
            }
            const std::string k = to_lower(kv.substr(0, eq));
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "delay" || k == "tplhty" || k == "tphlty" || k == "tplh" || k == "tphl") {
                def.xyce_dig_params.delay_s = std::max(def.xyce_dig_params.delay_s, std::max(0.0, v));
            } else if (k == "s0tsw") def.xyce_dig_params.s0tsw_s = std::max(0.0, v);
            else if (k == "s1tsw") def.xyce_dig_params.s1tsw_s = std::max(0.0, v);
            else if (k == "tsw") {
                def.xyce_dig_params.s0tsw_s = std::max(0.0, v);
                def.xyce_dig_params.s1tsw_s = std::max(0.0, v);
            } else if (k == "rload") def.xyce_dig_params.rload_ohms = std::max(0.0, v);
            else if (k == "cload") def.xyce_dig_params.cload_f = std::max(0.0, v);
            else if (k == "clo") def.xyce_dig_params.clo_f = std::max(0.0, v);
            else if (k == "chi") def.xyce_dig_params.chi_f = std::max(0.0, v);
            else if (k == "vref") def.xyce_dig_params.vref_v = v;
            /* Accept standard Xyce DIG and PSpice UGATE/UIO timing, load, and threshold qualifiers. */
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    if (type_low == "nmf" || type_low == "pmf" || type_low == "mesfet" ||
        type_low == "nhfet" || type_low == "phfet") {
        ModelDef def{};
        def.kind = ModelDef::Kind::Mesfet;
        def.mesfet_template.is_pmf = (type_low == "pmf" || type_low == "phfet");
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL " + type_tok);
            }
            const std::string k = to_lower(kv.substr(0, eq));
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "level") {
                int lvl = static_cast<int>(std::llround(v));
                if (lvl == 3 || lvl == 4 || lvl == 5 || lvl == 6) lvl = 2;
                if (lvl != 1 && lvl != 2) {
                    return line_err(
                        line_no, StatusCode::Unsupported,
                        "unsupported MESFET/HFET LEVEL=" + std::to_string(lvl) + " (supported: 1=Statz, 2=Curtice, 3/4=MESA, 5/6=HFET)");
                }
                def.mesfet_template.level = lvl;
            } else if (k == "vto" || k == "vt0") def.mesfet_template.vto_volts = v;
            else if (k == "beta") def.mesfet_template.beta_a_per_v2 = v;
            else if (k == "b") def.mesfet_template.b_doping = v;
            else if (k == "alpha") def.mesfet_template.alpha_per_v = v;
            else if (k == "lambda") def.mesfet_template.lambda_per_v = v;
            else if (k == "rd" || k == "rdi") def.mesfet_template.rd_ohms = v;
            else if (k == "rs" || k == "rsi") def.mesfet_template.rs_ohms = v;
            else if (k == "is") def.mesfet_template.is_amps = v;
            else if (k == "n") def.mesfet_template.n_emission = v;
            else if (k == "cgs") def.mesfet_template.cgs_farads = v;
            else if (k == "cgd") def.mesfet_template.cgd_farads = v;
            else if (k == "pb" || k == "vj" || k == "vbi") def.mesfet_template.pb_volts = v;
            else if (k == "fc") def.mesfet_template.fc = v;
            else if (k == "tnom") def.mesfet_template.tnom_c = v;
            else if (k == "kf" || k == "af" || k == "ts" || k == "td" || k == "tau" ||
                     k == "rg" || k == "gds" || k == "cd" || k == "rth0" || k == "cth0" ||
                     k == "vds_max" || k == "vgs_max" || k == "vgd_max" || k == "id_max" || k == "pd_max" ||
                     k == "vs" || k == "mu" || k == "mu1" || k == "mu2" || k == "d" || k == "d1" || k == "d2" ||
                     k == "m" || k == "sigma0" || k == "delfo" || k == "astar" || k == "vsigma" || k == "vsigmat" ||
                     k == "jsdf" || k == "tvto" || k == "tmu" || k == "tvs" || k == "tc" || k == "delta" ||
                     k == "nd" || k == "nd1" || k == "nd2" || k == "nmax" || k == "gamma" || k == "eta" ||
                     k == "p" || k == "phib" || k == "zeta" || k == "theta" || k == "mc" || k == "du" ||
                     k == "teta0" || k == "teta1" || k == "tlambda" || k == "tfl" || k == "rgs" || k == "rgd" ||
                     k == "ri" || k == "rf" || k == "cgso" || k == "cgdo" || k == "tf" || k == "tr" ||
                     k == "ggr" || k == "del" || k == "xchi" || k == "fl" || k == "flo" || k == "lambdahf" ||
                     k == "js1s" || k == "js1d" || k == "js2s" || k == "js2d" ||
                     k == "m1s" || k == "m1d" || k == "m2s" || k == "m2d" ||
                     k == "deld" || k == "dels" || k == "epsi" || k == "di" ||
                     k == "vt1" || k == "vt2" || k == "vmax" || k == "kn" ||
                     k == "delta1" || k == "delta2" || k == "delta3" || k == "delta4" || k == "delta5" ||
                     k == "pmax" || k == "cf" || k == "cgd0" || k == "cgs0" ||
                     k == "k1" || k == "k2" || k == "k3" || k == "vsat") {
                /* Accepted canonical SPICE3f5/ngspice MESFET/MESA/HFET model parameter. */
            } else {
                return line_err(
                    line_no, StatusCode::InvalidArgument,
                    "unsupported MESFET .MODEL parameter '" + k + "'");
            }
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    if (type_low == "core") {
        ModelDef def{};
        def.kind = ModelDef::Kind::Core;
        bool has_ms = false;
        std::optional<double> bs, br, hc;
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL CORE");
            }
            const std::string k = to_lower(kv.substr(0, eq));
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "ms") {
                def.core_template.ms_a_per_m = v;
                has_ms = true;
            } else if (k == "a") def.core_template.a_a_per_m = v;
            else if (k == "k") def.core_template.k_a_per_m = v;
            else if (k == "c") def.core_template.c_reversibility = v;
            else if (k == "alpha") def.core_template.alpha_interdomain = v;
            else if (k == "area") def.core_template.area_m2 = v;
            else if (k == "path" || k == "len") def.core_template.path_m = v;
            else if (k == "gap") def.core_template.gap_m = v;
            else if (k == "rw" || k == "rs") def.core_template.r_winding_ohms = v;
            else if (k == "lleak") def.core_template.l_leak_henries = v;
            else if (k == "bs" || k == "b_sat") bs = v;
            else if (k == "br") br = v;
            else if (k == "hc" || k == "h_c") hc = v;
            else if (k == "level" || k == "pack" || k == "p" || k == "r" || k == "f" || k == "mc" ||
                     k == "tc1" || k == "tc2" || k == "tnom" || k == "tref" || k == "temp" || k == "dtemp" ||
                     k == "bh_scale" || k == "bh_shift" || k == "cl" || k == "gam" || k == "const_k") {
                /* Accepted Xyce Jiles-Atherton / nonlinear CORE model qualifier. */
            } else {
                return line_err(
                    line_no, StatusCode::InvalidArgument,
                    "unsupported CORE .MODEL parameter '" + k + "'");
            }
        }
        if (bs.has_value() && !has_ms) {
            constexpr double kMu0 = 4.0 * std::numbers::pi * 1.0e-7;
            def.core_template.ms_a_per_m = std::max(1.0, *bs / kMu0);
            if (hc.has_value()) {
                def.core_template.k_a_per_m = std::max(0.0, *hc);
                const double br_ratio = (br.has_value() && *bs > 0.0) ? std::clamp(*br / *bs, 0.0, 0.9) : 0.5;
                def.core_template.a_a_per_m = std::max(1.0, *hc * (1.0 - br_ratio) + 5.0);
                def.core_template.alpha_interdomain = 0.0;
            }
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    if (type_low == "osdi") {
        ModelDef def{};
        def.kind = ModelDef::Kind::Osdi;
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL OSDI");
            }
            const std::string k = to_lower(kv.substr(0, eq));
            const std::string v_raw = kv.substr(eq + 1u);
            if (k == "lib" || k == "library") {
                def.osdi_library_path = state.resolve_osdi_path(unquote(v_raw));
            } else if (k == "model") {
                def.osdi_model_name = unquote(v_raw);
            } else {
                double v = 0.0;
                if (auto d = eval_value(line_no, v_raw, params, v); !d.ok()) return d;
                if (k == "lmin") { def.lmin_m = v; def.has_bin_bounds = true; }
                else if (k == "lmax") { def.lmax_m = v; def.has_bin_bounds = true; }
                else if (k == "wmin") { def.wmin_m = v; def.has_bin_bounds = true; }
                else if (k == "wmax") { def.wmax_m = v; def.has_bin_bounds = true; }
                def.osdi_model_params.emplace_back(k, v);
            }
        }
        if (def.osdi_library_path.empty() && !state.registered_osdi_libs.empty()) {
            def.osdi_library_path = state.registered_osdi_libs.back();
            def.osdi_candidate_libs = state.registered_osdi_libs;
        }
        if (def.osdi_library_path.empty() || def.osdi_model_name.empty()) {
            return line_err(line_no, StatusCode::InvalidArgument, ".MODEL OSDI requires lib and model");
        }
        state.register_model(model_name, std::move(def));
        return Diagnostic::success();
    }

    if (type_low == "ltra" || type_low == "txl") {
        ModelDef def{};
        def.kind = ModelDef::Kind::Ltra;
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                const std::string flag = to_lower(kv);
                if (flag == "steplimit" || flag == "nosteplimit" || flag == "truncnr" ||
                    flag == "truncdontcut" || flag == "lininterp" || flag == "quadinterp" ||
                    flag == "mixedinterp" || flag == "nocontrol" || flag == "noprint" ||
                    flag == "compactrel" || flag == "noinit" || flag == "all" ||
                    flag == "step" || flag == "dontcut" || flag == "trycompact" || flag == "compact") {
                    /* Accepted canonical SPICE3f5 LTRA control flag. */
                    continue;
                }
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL " + type_tok);
            }
            const std::string k = to_lower(kv.substr(0, eq));
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "r") def.ltra_params.r_per_m = v;
            else if (k == "l") def.ltra_params.l_per_m = v;
            else if (k == "g") def.ltra_params.g_per_m = v;
            else if (k == "c") def.ltra_params.c_per_m = v;
            else if (k == "len" || k == "length") def.ltra_params.length_m = v;
            else if (k == "nsegs" || k == "nseg" || k == "sections") {
                def.ltra_params.nsegs = static_cast<std::size_t>(std::clamp(std::llround(v), 1LL, 256LL));
            } else if (k == "rel" || k == "abs" || k == "compactrel" || k == "compactabs" ||
                       k == "choprel" || k == "chopabs" || k == "maxsafe" || k == "stline" ||
                       k == "nl" || k == "f" || k == "steplimit" || k == "nosteplimit" ||
                       k == "truncnr" || k == "truncdontcut" || k == "lininterp" ||
                       k == "quadinterp" || k == "mixedinterp" || k == "nocontrol") {
                /* Accepted canonical SPICE3f5/ngspice LTRA step/truncation/interpolation parameter. */
            } else {
                return line_err(line_no, StatusCode::InvalidArgument, "unsupported LTRA/TXL .MODEL parameter '" + k + "'");
            }
        }
        if (def.ltra_params.length_m <= 0.0 || def.ltra_params.r_per_m < 0.0 ||
            def.ltra_params.l_per_m < 0.0 || def.ltra_params.g_per_m < 0.0 || def.ltra_params.c_per_m < 0.0) {
            return line_err(line_no, StatusCode::InvalidArgument, "invalid negative/nonpositive LTRA/TXL parameters");
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    if (type_low == "transline") {
        ModelDef def{};
        def.kind = ModelDef::Kind::Transline;
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL TRANSLINE");
            }
            const std::string k = to_lower(kv.substr(0, eq));
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "r") def.transline_params.r_per_m = v;
            else if (k == "l") def.transline_params.l_per_m = v;
            else if (k == "g") def.transline_params.g_per_m = v;
            else if (k == "c") def.transline_params.c_per_m = v;
            else if (k == "len" || k == "length") def.transline_params.length_m = v;
            else if (k == "lumps" || k == "nsegs" || k == "sections") {
                def.transline_params.lumps = static_cast<std::size_t>(std::clamp(std::llround(v), 1LL, 2048LL));
            } else if (k == "elev" || k == "temp" || k == "dtemp") {
                /* Accepted auxiliary TRANSLINE metadata. */
            } else {
                return line_err(line_no, StatusCode::InvalidArgument, "unsupported TRANSLINE .MODEL parameter '" + k + "'");
            }
        }
        if (def.transline_params.r_per_m < 0.0 || def.transline_params.l_per_m < 0.0 ||
            def.transline_params.g_per_m < 0.0 || def.transline_params.c_per_m < 0.0) {
            return line_err(line_no, StatusCode::InvalidArgument, "negative TRANSLINE .MODEL parameter");
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    if (type_low == "lin") {
        std::string tstone_raw;
        double default_z0 = 50.0;
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL LIN");
            }
            const std::string k = to_lower(kv.substr(0, eq));
            const std::string vstr = unquote(kv.substr(eq + 1u));
            if (k == "tstonefile") {
                tstone_raw = vstr;
            } else if (k == "z0" || k == "r") {
                double zv = 50.0;
                if (eval_value(line_no, vstr, params, zv).ok() && zv > 0.0) default_z0 = zv;
            } else if (k == "interpolation" || k == "extrapolation" || k == "dataformat" ||
                       k == "highfreq" || k == "lowfreq" || k == "gmin" || k == "dc" ||
                       k == "order" || k == "lump" || k == "passivity" || k == "causality") {
                /* Accepted Xyce YLIN modeling metadata. */
            } else {
                return line_err(line_no, StatusCode::InvalidArgument, "unsupported LIN .MODEL parameter '" + k + "'");
            }
        }
        if (tstone_raw.empty()) {
            return line_err(line_no, StatusCode::InvalidArgument, ".MODEL LIN requires TSTONEFILE=<path>");
        }
        namespace fs = std::filesystem;
        std::string clean_ts = tstone_raw;
        std::replace(clean_ts.begin(), clean_ts.end(), '\\', '/');
        fs::path ts_path = clean_ts;
        if (ts_path.is_relative() && !state.parse_opts.base_dir.empty()) {
            ts_path = fs::path(state.parse_opts.base_dir) / ts_path;
        }
        std::ifstream ts_ifs(ts_path);
        if (!ts_ifs) {
            std::error_code ec;
            if (ts_path.has_parent_path() && fs::is_directory(ts_path.parent_path(), ec)) {
                const std::string want = to_lower(ts_path.filename().string());
                for (const auto& ent : fs::directory_iterator(ts_path.parent_path(), ec)) {
                    if (to_lower(ent.path().filename().string()) == want) {
                        ts_ifs.open(ent.path());
                        break;
                    }
                }
            }
        }
        if (!ts_ifs) {
            return line_err(line_no, StatusCode::InvalidArgument, "cannot open Touchstone file '" + tstone_raw + "'");
        }
        /* Strict fail-closed Touchstone v1/v2 parser for .MODEL LIN. */
        bool is_v2 = false;
        bool saw_version = false;
        bool saw_option = false;
        bool in_network_data = false;
        std::size_t n_ports = 0u;
        std::size_t expected_freqs = 0u;
        bool order_21_12 = true;
        std::string param_type = "s";
        std::string data_fmt = "ri";
        double z0 = default_z0;
        std::vector<double> data_nums;
        std::string raw_line;
        while (std::getline(ts_ifs, raw_line)) {
            const std::size_t bang = raw_line.find('!');
            if (bang != std::string::npos) raw_line.resize(bang);
            const std::string tl = trim(raw_line);
            if (tl.empty()) continue;
            if (tl[0] == '[') {
                const std::size_t rb = tl.find(']');
                if (rb == std::string::npos) {
                    return line_err(line_no, StatusCode::InvalidArgument, "malformed Touchstone keyword line");
                }
                const std::string kw = to_lower(trim(tl.substr(1u, rb - 1u)));
                const std::string rest = trim(tl.substr(rb + 1u));
                if (kw == "version") {
                    if (rest != "2.0") {
                        return line_err(line_no, StatusCode::InvalidArgument, "unsupported Touchstone version '" + rest + "'");
                    }
                    is_v2 = true;
                    saw_version = true;
                } else if (kw == "number of ports") {
                    char* ep = nullptr;
                    const long np = std::strtol(rest.c_str(), &ep, 10);
                    if (ep == rest.c_str() || np < 1 || np > 16) {
                        return line_err(line_no, StatusCode::InvalidArgument, "invalid Touchstone [Number of Ports]");
                    }
                    n_ports = static_cast<std::size_t>(np);
                } else if (kw == "number of frequencies") {
                    char* ep = nullptr;
                    const long nf = std::strtol(rest.c_str(), &ep, 10);
                    if (ep == rest.c_str() || nf < 1) {
                        return line_err(line_no, StatusCode::InvalidArgument, "invalid Touchstone [Number of Frequencies]");
                    }
                    expected_freqs = static_cast<std::size_t>(nf);
                } else if (kw == "two-port data order") {
                    const std::string ord = to_lower(rest);
                    if (ord == "12_21") order_21_12 = false;
                    else if (ord == "21_12") order_21_12 = true;
                    else return line_err(line_no, StatusCode::InvalidArgument, "invalid Touchstone [Two-Port Data Order]");
                } else if (kw == "network data") {
                    in_network_data = true;
                } else if (kw == "end") {
                    break;
                } else if (kw == "reference") {
                    std::istringstream riss(rest);
                    double r0 = 0.0;
                    if (riss >> r0 && r0 > 0.0) z0 = r0;
                } else if (kw == "matrix format") {
                    const std::string mf = to_lower(rest);
                    if (mf != "full" && mf != "lower" && mf != "upper") {
                        return line_err(line_no, StatusCode::InvalidArgument, "invalid Touchstone [Matrix Format]");
                    }
                }
                continue;
            }
            if (tl[0] == '#') {
                if (saw_option) {
                    return line_err(line_no, StatusCode::InvalidArgument, "duplicate Touchstone option line");
                }
                saw_option = true;
                std::istringstream oiss(tl.substr(1u));
                std::string tok;
                while (oiss >> tok) {
                    const std::string lt = to_lower(tok);
                    if (lt == "s" || lt == "y" || lt == "z") param_type = lt;
                    else if (lt == "ri" || lt == "ma" || lt == "db") data_fmt = lt;
                    else if (lt == "r") {
                        double rv = 0.0;
                        if (!(oiss >> rv) || !std::isfinite(rv) || rv <= 0.0) {
                            return line_err(line_no, StatusCode::InvalidArgument, "invalid Touchstone R reference impedance");
                        }
                        z0 = rv;
                    } else if (lt == "hz" || lt == "khz" || lt == "mhz" || lt == "ghz") {
                        /* Accepted frequency unit. */
                    } else {
                        return line_err(line_no, StatusCode::InvalidArgument, "invalid Touchstone option token '" + tok + "'");
                    }
                }
                continue;
            }
            if (!saw_option) {
                return line_err(line_no, StatusCode::InvalidArgument, "Touchstone file missing '#' option line before data");
            }
            if (is_v2 && !in_network_data) {
                return line_err(line_no, StatusCode::InvalidArgument, "Touchstone 2.0 data before [Network Data]");
            }
            std::istringstream diss(tl);
            std::string ntok;
            while (diss >> ntok) {
                char* ep = nullptr;
                const double dv = std::strtod(ntok.c_str(), &ep);
                if (ep == ntok.c_str() || *ep != '\0' || !std::isfinite(dv)) {
                    return line_err(line_no, StatusCode::InvalidArgument, "invalid numeric token in Touchstone data");
                }
                data_nums.push_back(dv);
            }
        }
        if (!saw_option || data_nums.empty()) {
            return line_err(line_no, StatusCode::InvalidArgument, "Touchstone file missing option line or network data");
        }
        if (n_ports == 0u) {
            const std::string ext = to_lower(ts_path.extension().string());
            if (ext.size() == 4u && ext[0] == '.' && (ext[1] == 's' || ext[1] == 'y' || ext[1] == 'z') &&
                ext[3] == 'p' && ext[2] >= '1' && ext[2] <= '9') {
                n_ports = static_cast<std::size_t>(ext[2] - '0');
            } else {
                return line_err(line_no, StatusCode::InvalidArgument, "cannot determine Touchstone port count");
            }
        }
        if (is_v2 && (!saw_version || expected_freqs == 0u)) {
            return line_err(line_no, StatusCode::InvalidArgument, "incomplete Touchstone 2.0 header");
        }
        const std::size_t vals_per_freq = 1u + 2u * n_ports * n_ports;
        if (data_nums.size() < vals_per_freq || (data_nums.size() % vals_per_freq) != 0u) {
            return line_err(line_no, StatusCode::InvalidArgument, "malformed Touchstone network data length");
        }
        const std::size_t n_freqs = data_nums.size() / vals_per_freq;
        if (expected_freqs > 0u && n_freqs != expected_freqs) {
            return line_err(line_no, StatusCode::InvalidArgument, "Touchstone frequency count mismatch");
        }
        auto to_complex = [&](double a, double b) -> std::complex<double> {
            if (data_fmt == "ri") return {a, b};
            constexpr double kDeg = 3.14159265358979323846 / 180.0;
            if (data_fmt == "ma") return {a * std::cos(b * kDeg), a * std::sin(b * kDeg)};
            const double mag = std::pow(10.0, a / 20.0);
            return {mag * std::cos(b * kDeg), mag * std::sin(b * kDeg)};
        };
        /* Extract lowest-frequency matrix M (row-major n_ports x n_ports). */
        std::vector<std::complex<double>> mat(n_ports * n_ports, {0.0, 0.0});
        for (std::size_t i = 0u; i < n_ports; ++i) {
            for (std::size_t j = 0u; j < n_ports; ++j) {
                std::size_t pair_idx = i * n_ports + j;
                if (n_ports == 2u && order_21_12) {
                    if (i == 0u && j == 1u) pair_idx = 2u;
                    else if (i == 1u && j == 0u) pair_idx = 1u;
                }
                const std::size_t off = 1u + 2u * pair_idx;
                mat[i * n_ports + j] = to_complex(data_nums[off], data_nums[off + 1u]);
            }
        }
        /* Convert M -> Y matrix at DC/lowest frequency using Gaussian elimination. */
        auto invert_cmat = [&](std::vector<std::complex<double>> a, std::vector<std::complex<double>>& inv) -> bool {
            inv.assign(n_ports * n_ports, {0.0, 0.0});
            for (std::size_t i = 0u; i < n_ports; ++i) inv[i * n_ports + i] = {1.0, 0.0};
            for (std::size_t k = 0u; k < n_ports; ++k) {
                std::size_t piv = k;
                double best = std::abs(a[k * n_ports + k]);
                for (std::size_t i = k + 1u; i < n_ports; ++i) {
                    const double v = std::abs(a[i * n_ports + k]);
                    if (v > best) { best = v; piv = i; }
                }
                if (best < 1.0e-12) return false;
                if (piv != k) {
                    for (std::size_t j = 0u; j < n_ports; ++j) {
                        std::swap(a[k * n_ports + j], a[piv * n_ports + j]);
                        std::swap(inv[k * n_ports + j], inv[piv * n_ports + j]);
                    }
                }
                const auto d = a[k * n_ports + k];
                for (std::size_t j = 0u; j < n_ports; ++j) {
                    a[k * n_ports + j] /= d;
                    inv[k * n_ports + j] /= d;
                }
                for (std::size_t i = 0u; i < n_ports; ++i) {
                    if (i == k) continue;
                    const auto f = a[i * n_ports + k];
                    for (std::size_t j = 0u; j < n_ports; ++j) {
                        a[i * n_ports + j] -= f * a[k * n_ports + j];
                        inv[i * n_ports + j] -= f * inv[k * n_ports + j];
                    }
                }
            }
            return true;
        };
        std::vector<std::complex<double>> ymat(n_ports * n_ports, {0.0, 0.0});
        if (param_type == "y") {
            ymat = mat;
        } else if (param_type == "z") {
            if (!invert_cmat(mat, ymat)) {
                for (std::size_t i = 0u; i < n_ports; ++i) mat[i * n_ports + i] += 1.0e-9;
                if (!invert_cmat(mat, ymat)) {
                    return line_err(line_no, StatusCode::NumericalFailure, "singular Touchstone Z matrix");
                }
            }
        } else {
            /* S -> Y = (1/Z0) * (I - S) * (I + S)^-1 */
            std::vector<std::complex<double>> ims(n_ports * n_ports, {0.0, 0.0});
            std::vector<std::complex<double>> ips(n_ports * n_ports, {0.0, 0.0});
            for (std::size_t i = 0u; i < n_ports; ++i) {
                for (std::size_t j = 0u; j < n_ports; ++j) {
                    const double id = (i == j) ? 1.0 : 0.0;
                    ims[i * n_ports + j] = id - mat[i * n_ports + j];
                    ips[i * n_ports + j] = id + mat[i * n_ports + j];
                }
            }
            std::vector<std::complex<double>> ips_inv;
            if (!invert_cmat(ips, ips_inv)) {
                for (std::size_t i = 0u; i < n_ports; ++i) ips[i * n_ports + i] += 1.0e-9;
                if (!invert_cmat(ips, ips_inv)) {
                    return line_err(line_no, StatusCode::NumericalFailure, "singular Touchstone (I+S) matrix");
                }
            }
            const double inv_z0 = 1.0 / z0;
            for (std::size_t i = 0u; i < n_ports; ++i) {
                for (std::size_t j = 0u; j < n_ports; ++j) {
                    std::complex<double> acc{0.0, 0.0};
                    for (std::size_t k = 0u; k < n_ports; ++k) {
                        acc += ims[i * n_ports + k] * ips_inv[k * n_ports + j];
                    }
                    ymat[i * n_ports + j] = acc * inv_z0;
                }
            }
        }
        ModelDef def{};
        def.kind = ModelDef::Kind::Lin;
        def.lin_params.n_ports = n_ports;
        def.lin_params.z0_ohms = z0;
        def.lin_params.dc_y.resize(n_ports * n_ports, 0.0);
        for (std::size_t i = 0u; i < n_ports * n_ports; ++i) {
            def.lin_params.dc_y[i] = ymat[i].real();
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    if (type_low == "cpl") {
        ModelDef def{};
        def.kind = ModelDef::Kind::Cpl;
        auto unpack_upper_tri = [&](const std::vector<double>& vals, std::vector<double>& out_mat, std::size_t& out_dim) -> bool {
            /* Solve N*(N+1)/2 == vals.size() for N in [1..16]. */
            std::size_t dim = 0u;
            for (std::size_t n = 1u; n <= 16u; ++n) {
                if (n * (n + 1u) / 2u == vals.size()) {
                    dim = n;
                    break;
                }
            }
            if (dim == 0u) return false;
            out_dim = dim;
            out_mat.assign(dim * dim, 0.0);
            std::size_t pos = 0u;
            for (std::size_t r = 0u; r < dim; ++r) {
                for (std::size_t c = r; c < dim; ++c) {
                    const double val = vals[pos++];
                    out_mat[r * dim + c] = val;
                    out_mat[c * dim + r] = val;
                }
            }
            return true;
        };
        bool has_matrix = false;
        std::size_t mat_dim = 0u;
        for (std::size_t ki = 0u; ki < kv_tokens.size(); ++ki) {
            const std::string& kv = kv_tokens[ki];
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL CPL");
            }
            const std::string k = to_lower(kv.substr(0, eq));
            if (k == "r" || k == "l" || k == "g" || k == "c") {
                std::vector<double> vals;
                double first_v = 0.0;
                if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, first_v); !d.ok()) return d;
                vals.push_back(first_v);
                while (ki + 1u < kv_tokens.size() && kv_tokens[ki + 1u].find('=') == std::string::npos) {
                    double nv = 0.0;
                    if (auto d = eval_value(line_no, kv_tokens[ki + 1u], params, nv); !d.ok()) return d;
                    vals.push_back(nv);
                    ++ki;
                }
                if (vals.size() == 1u) {
                    if (k == "r") def.cpl_params.r_per_m = vals[0];
                    else if (k == "l") def.cpl_params.l_per_m = vals[0];
                    else if (k == "g") def.cpl_params.g_per_m = vals[0];
                    else if (k == "c") def.cpl_params.c_per_m = vals[0];
                } else {
                    std::vector<double> mat;
                    std::size_t dim = 0u;
                    if (!unpack_upper_tri(vals, mat, dim)) {
                        return line_err(line_no, StatusCode::InvalidArgument,
                                        "CPL matrix '" + k + "' expects N*(N+1)/2 upper-triangular entries");
                    }
                    if (mat_dim != 0u && mat_dim != dim) {
                        return line_err(line_no, StatusCode::InvalidArgument, "mismatched CPL matrix dimensions");
                    }
                    mat_dim = dim;
                    has_matrix = true;
                    def.cpl_params.n_lines = dim;
                    if (k == "r") { def.cpl_params.r_mat = std::move(mat); def.cpl_params.r_per_m = vals[0]; }
                    else if (k == "l") { def.cpl_params.l_mat = std::move(mat); def.cpl_params.l_per_m = vals[0]; }
                    else if (k == "g") { def.cpl_params.g_mat = std::move(mat); def.cpl_params.g_per_m = vals[0]; }
                    else if (k == "c") { def.cpl_params.c_mat = std::move(mat); def.cpl_params.c_per_m = vals[0]; }
                }
                continue;
            }
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "rm") def.cpl_params.rm_per_m = v;
            else if (k == "lm") def.cpl_params.lm_per_m = v;
            else if (k == "gm") def.cpl_params.gm_per_m = v;
            else if (k == "cm") def.cpl_params.cm_per_m = v;
            else if (k == "len" || k == "length") def.cpl_params.length_m = v;
            else if (k == "nsegs" || k == "nseg" || k == "sections") {
                def.cpl_params.nsegs = static_cast<std::size_t>(std::clamp(std::llround(v), 1LL, 128LL));
                def.cpl_params.nsegs_explicit = true;
            } else {
                return line_err(line_no, StatusCode::InvalidArgument, "unsupported CPL .MODEL parameter '" + k + "'");
            }
        }
        if (def.cpl_params.length_m <= 0.0 || def.cpl_params.r_per_m < 0.0 ||
            def.cpl_params.l_per_m < 0.0 || def.cpl_params.c_per_m < 0.0 ||
            (!has_matrix &&
             (std::abs(def.cpl_params.lm_per_m) >= (def.cpl_params.l_per_m > 0.0 ? def.cpl_params.l_per_m : 1.0) ||
              def.cpl_params.cm_per_m < 0.0 || def.cpl_params.cm_per_m > def.cpl_params.c_per_m))) {
            return line_err(line_no, StatusCode::InvalidArgument, "invalid/non-passive CPL model parameters");
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }
    if (type_low == "r" || type_low == "res" || type_low == "c" || type_low == "cap" || type_low == "l" || type_low == "ind") {
        ModelDef def{};
        if (type_low == "r" || type_low == "res") def.kind = ModelDef::Kind::Resistor;
        else if (type_low == "c" || type_low == "cap") def.kind = ModelDef::Kind::Capacitor;
        else def.kind = ModelDef::Kind::Inductor;
        def.passive_params.tnom_c = state.options.tnom_c;

        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in passive .MODEL, got '" + kv + "'");
            }
            const std::string k = to_lower(kv.substr(0, eq));
            double v = 0.0;
            if (auto d = eval_value(line_no, kv.substr(eq + 1u), params, v); !d.ok()) return d;
            if (k == "tc1" || k == "tc" || k == "tcr1" || k == "tcc1" || k == "tcl1") def.passive_params.tc1 = v;
            else if (k == "tc2" || k == "tcr2" || k == "tcc2" || k == "tcl2") def.passive_params.tc2 = v;
            else if (k == "tnom" || k == "tref") def.passive_params.tnom_c = v;
            else if (k == "rsh") def.passive_params.rsh = v;
            else if (k == "defw") def.passive_params.defw = v;
            else if (k == "narrow" || k == "dw" || k == "dwr") def.passive_params.narrow = v;
            else if (def.kind == ModelDef::Kind::Resistor && k == "resistivity") def.passive_params.resistivity = v;
            else if (k == "cj" || k == "cox") def.passive_params.cj = v;
            else if (k == "cjsw" || k == "capsw") def.passive_params.cjsw = v;
            else if ((def.kind == ModelDef::Kind::Resistor && (k == "r" || k == "resistance")) ||
                     (def.kind == ModelDef::Kind::Capacitor && k == "c") ||
                     (def.kind == ModelDef::Kind::Inductor && k == "l")) {
                def.passive_params.default_value = v;
            } else if (def.kind == ModelDef::Kind::Resistor && k == "tce") {
                def.passive_params.tce = v;
                def.passive_params.has_tce = true;
            } else if (k == "dl" || k == "dlr" || k == "defl" || k == "shrink" || k == "kf" || k == "af" ||
                     k == "di" || k == "thick" || k == "cap" || k == "rend" || k == "vc1" || k == "vc2" ||
                     k == "level" || k == "r" || k == "c" || k == "l" || k == "scale" || k == "m" ||
                     k == "noise" || k == "noisy" || k == "ef" || k == "wf" || k == "lf" || k == "tce" ||
                     k == "temp" || k == "dtemp" || k == "resistivity" || k == "heatcapacity" ||
                     k == "bv_max" || k == "v_max" || k == "i_max" || k == "p_max" || k == "rth0" || k == "cth0" ||
                     k == "c0" || k == "c1" || k == "c2" || k == "l0" || k == "l1" || k == "l2") {
                /* Accept standard SPICE3f5/ngspice/foundry passive .MODEL attributes. */
            } else {
                return line_err(line_no, StatusCode::InvalidArgument, "unsupported passive .MODEL parameter '" + k + "'");
            }
        }
        state.register_model(model_name, std::move(def));
        return Diagnostic::success();
    }

    /* Implicit OSDI Verilog-A module binding (IHP SG13G2 / ngspice pre_osdi convention):
     * e.g. `.MODEL sg13_lv_nmos psp103 (TYPE=1 TOX=...)` after `.OSDI` or `.control pre_osdi`. */
    if (!state.registered_osdi_libs.empty()) {
        ModelDef def{};
        def.kind = ModelDef::Kind::Osdi;
        def.osdi_model_name = type_tok;
        def.osdi_library_path = state.registered_osdi_libs.back();
        def.osdi_candidate_libs = state.registered_osdi_libs;
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL " + type_tok);
            }
            const std::string k = to_lower(kv.substr(0, eq));
            const std::string v_raw = kv.substr(eq + 1u);
            if (k == "lib" || k == "library") {
                def.osdi_library_path = state.resolve_osdi_path(unquote(v_raw));
                def.osdi_candidate_libs.clear();
                continue;
            }
            double v = 0.0;
            if (auto d = eval_value(line_no, v_raw, params, v); !d.ok()) return d;
            if (k == "lmin") { def.lmin_m = v; def.has_bin_bounds = true; }
            else if (k == "lmax") { def.lmax_m = v; def.has_bin_bounds = true; }
            else if (k == "wmin") { def.wmin_m = v; def.has_bin_bounds = true; }
            else if (k == "wmax") { def.wmax_m = v; def.has_bin_bounds = true; }
            def.osdi_model_params.emplace_back(k, v);
        }
        state.register_model(model_name, std::move(def));
        return Diagnostic::success();
    }

    if (type_low == "d_nand" || type_low == "d_and" || type_low == "d_or" || type_low == "d_nor" ||
        type_low == "d_xor" || type_low == "d_xnor" || type_low == "d_inverter" || type_low == "d_buffer" ||
        type_low == "d_tristate" ||
        type_low == "adc_bridge" || type_low == "dac_bridge" || type_low == "bidi_bridge" ||
        type_low == "d_to_real" || type_low == "d_pullup" || type_low == "d_pulldown" ||
        type_low == "real_to_v" || type_low == "real_gain" || type_low == "real_delay") {
        ModelDef def{};
        def.kind = ModelDef::Kind::Xspice;
        def.xspice_params.model_type = type_low;
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL " + type_tok);
            }
            const std::string k = to_lower(kv.substr(0, eq));
            std::string v_raw = trim(kv.substr(eq + 1u));
            if (v_raw.size() >= 2u && v_raw.front() == '[' && v_raw.back() == ']') {
                v_raw = trim(v_raw.substr(1u, v_raw.size() - 2u));
                const std::size_t sp = v_raw.find_first_of(" \t,");
                if (sp != std::string::npos) v_raw = v_raw.substr(0, sp);
            }
            double v = 0.0;
            if (auto d = eval_value(line_no, v_raw, params, v); !d.ok()) return d;
            if (k == "rise_delay" || k == "delay") {
                def.xspice_params.rise_delay_s = std::max(0.0, v);
                def.xspice_params.num_params[k] = std::max(0.0, v);
            } else if (k == "fall_delay") def.xspice_params.fall_delay_s = std::max(0.0, v);
            else if (k == "input_load" || k == "load") def.xspice_params.input_load_f = std::max(0.0, v);
            else if (k == "in_low") def.xspice_params.in_low_v = v;
            else if (k == "in_high") def.xspice_params.in_high_v = v;
            else if (k == "out_low") def.xspice_params.out_low_v = v;
            else if (k == "out_high") def.xspice_params.out_high_v = v;
            else if (k == "out_undef") def.xspice_params.out_undef_v = v;
            else if (k == "t_rise" || k == "rise_time") def.xspice_params.t_rise_s = std::max(0.0, v);
            else if (k == "t_fall" || k == "fall_time") def.xspice_params.t_fall_s = std::max(0.0, v);
            else if (k == "r_out" || k == "r_load" || k == "gain" || k == "offset" ||
                     k == "zero" || k == "one" || k == "in_offset" || k == "out_offset" ||
                     k == "transition_time" || k == "ic") {
                def.xspice_params.num_params[k] = v;
            } else if (k == "inertial_delay" || k == "drive_low" || k == "drive_high" ||
                       k == "direction" || k == "v_high" || k == "v_low" ||
                       k == "enable_load") {
                /* Accepted optional XSPICE bridge/gate/pull/tristate parameters. */
            } else {
                return line_err(
                    line_no, StatusCode::InvalidArgument,
                    "unsupported XSPICE .MODEL parameter '" + k + "'");
            }
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    auto xspice_analog_kind = [](const std::string& t) -> std::optional<core::XspiceAnalogKind> {
        if (t == "potentiometer") return core::XspiceAnalogKind::Potentiometer;
        if (t == "pswitch") return core::XspiceAnalogKind::Pswitch;
        if (t == "climit") return core::XspiceAnalogKind::Climit;
        if (t == "ilimit") return core::XspiceAnalogKind::Ilimit;
        if (t == "sidiode") return core::XspiceAnalogKind::Sidiode;
        if (t == "spice2poly") return core::XspiceAnalogKind::Spice2Poly;
        if (t == "multi_input_pwl") return core::XspiceAnalogKind::MultiInputPwl;
        if (t == "hyst") return core::XspiceAnalogKind::Hyst;
        if (t == "pwlts") return core::XspiceAnalogKind::Pwlts;
        if (t == "inductoric") return core::XspiceAnalogKind::InductorIc;
        if (t == "int") return core::XspiceAnalogKind::Int;
        if (t == "memristor") return core::XspiceAnalogKind::Memristor;
        if (t == "delay") return core::XspiceAnalogKind::Delay;
        if (t == "tline") return core::XspiceAnalogKind::Tline;
        if (t == "cpline") return core::XspiceAnalogKind::Cpline;
        if (t == "xfer") return core::XspiceAnalogKind::Xfer;
        if (t == "adc") return core::XspiceAnalogKind::Adc;
        if (t == "dac") return core::XspiceAnalogKind::Dac;
        if (t == "gain") return core::XspiceAnalogKind::Gain;
        if (t == "summer") return core::XspiceAnalogKind::Summer;
        if (t == "mult") return core::XspiceAnalogKind::Mult;
        if (t == "divide") return core::XspiceAnalogKind::Divide;
        if (t == "limit") return core::XspiceAnalogKind::Limit;
        if (t == "pwl") return core::XspiceAnalogKind::Pwl;
        if (t == "d_dff") return core::XspiceAnalogKind::DDff;
        if (t == "d_fdiv") return core::XspiceAnalogKind::DFdiv;
        if (t == "d_osc") return core::XspiceAnalogKind::DOsc;
        if (t == "d_jkff") return core::XspiceAnalogKind::DJkff;
        if (t == "d_dlatch") return core::XspiceAnalogKind::DDlatch;
        if (t == "filesource") return core::XspiceAnalogKind::FileSource;
        if (t == "d_source") return core::XspiceAnalogKind::DSource;
        if (t == "d_state") return core::XspiceAnalogKind::DState;
        if (t == "d_ram") return core::XspiceAnalogKind::DRam;
        if (t == "d_vcd") return core::XspiceAnalogKind::DVcd;
        if (t == "table2d") return core::XspiceAnalogKind::Table2d;
        if (t == "table3d") return core::XspiceAnalogKind::Table3d;
        if (t == "d_process") return core::XspiceAnalogKind::DProcess;
        return std::nullopt;
    };
    if (const auto ak = xspice_analog_kind(type_low); ak.has_value()) {
        ModelDef def{};
        def.kind = ModelDef::Kind::Xspice;
        def.xspice_params.model_type = type_low;
        def.xspice_params.is_analog = true;
        def.xspice_params.analog_kind = *ak;
        for (const auto& kv : kv_tokens) {
            const std::size_t eq = kv.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "expected key=value in .MODEL " + type_tok);
            }
            const std::string k = to_lower(kv.substr(0, eq));
            const std::string raw = trim(kv.substr(eq + 1u));
            const std::string rlow = to_lower(raw);
            if (raw.size() >= 2u && raw.front() == '[' && raw.back() == ']') {
                const std::string inner = raw.substr(1u, raw.size() - 2u);
                const auto elems = tokenize_spice_line(inner);
                std::vector<double> arr;
                std::vector<std::string> str_arr;
                bool is_str_arr = false;
                arr.reserve(elems.size());
                for (const auto& et : elems) {
                    if (et == "," || et.empty()) continue;
                    double ev = 0.0;
                    if (!is_str_arr && eval_value(line_no, et, params, ev).ok()) {
                        arr.push_back(ev);
                    } else {
                        is_str_arr = true;
                        str_arr.push_back(unquote(et));
                    }
                }
                if (is_str_arr) {
                    std::size_t sidx = 0u;
                    for (const auto& et : elems) {
                        if (et == "," || et.empty()) continue;
                        def.xspice_params.str_params[k + ":" + std::to_string(sidx++)] = unquote(et);
                    }
                    def.xspice_params.num_params[k + ":count"] = static_cast<double>(sidx);
                } else {
                    def.xspice_params.arr_params[k] = std::move(arr);
                }
            } else if (raw.size() >= 2u && raw.front() == '\'' && raw.back() == '\'' &&
                       k != "file" && k != "input_file" && k != "state_file" && k != "signals" &&
                       k != "simulation" && k != "sim_args" && k != "process_file" && k != "process_params") {
                double v = 0.0;
                if (eval_value(line_no, raw, params, v).ok()) {
                    def.xspice_params.num_params[k] = v;
                } else {
                    def.xspice_params.str_params[k] = to_lower(raw.substr(1u, raw.size() - 2u));
                }
            } else if (raw.size() >= 2u &&
                       ((raw.front() == '"' && raw.back() == '"') || (raw.front() == '\'' && raw.back() == '\''))) {
                const std::string s = raw.substr(1u, raw.size() - 2u);
                def.xspice_params.str_params[k] =
                    (k == "file" || k == "input_file" || k == "state_file" || k == "signals" ||
                     k == "process_file" || k == "process_params")
                        ? s
                        : to_lower(s);
            } else if (rlow == "true" || rlow == "false") {
                def.xspice_params.bool_params[k] = (rlow == "true");
            } else {
                double v = 0.0;
                if (auto d = eval_value(line_no, raw, params, v); !d.ok()) return d;
                def.xspice_params.num_params[k] = v;
            }
        }
        state.models[model_name] = std::move(def);
        return Diagnostic::success();
    }

    return line_err(line_no, StatusCode::Unsupported, "unsupported .MODEL type '" + type_tok + "'");
}

Diagnostic elaborate_lines(
    const std::vector<LogicalLine>& lines,
    const std::string& scope_prefix,
    const PortMap& port_map,
    ParamMap& local_params,
    ElaboratorState& state,
    SplicedPass1Collector* splice_out = nullptr);

/* Generate exact SPICE2G6/ngspice POLY(n) multi-variable polynomial expression string. */
std::string build_poly_expr(
    const std::vector<std::string>& vars,
    const std::vector<double>& coeffs) {
    if (coeffs.empty()) return "0";
    const std::size_t n = vars.size();
    std::ostringstream oss;
    oss << std::setprecision(17);
    bool first_term = true;
    std::size_t cidx = 0;

    std::function<void(std::size_t, int, std::vector<int>&)> emit_deg =
        [&](std::size_t var_idx, int remaining, std::vector<int>& exps) {
            if (cidx >= coeffs.size()) return;
            if (var_idx + 1u == n) {
                exps[var_idx] = remaining;
                const double c = coeffs[cidx++];
                if (c != 0.0) {
                    if (!first_term) oss << " + ";
                    oss << "(" << c << ")";
                    for (std::size_t v = 0; v < n; ++v) {
                        for (int p = 0; p < exps[v]; ++p) {
                            oss << "*(" << vars[v] << ")";
                        }
                    }
                    first_term = false;
                }
                return;
            }
            for (int p = remaining; p >= 0 && cidx < coeffs.size(); --p) {
                exps[var_idx] = p;
                emit_deg(var_idx + 1u, remaining - p, exps);
            }
        };

    std::vector<int> exps(n, 0);
    for (int deg = 0; cidx < coeffs.size(); ++deg) {
        emit_deg(0u, deg, exps);
    }
    return first_term ? std::string("0") : oss.str();
}

/* Strip optional enclosing braces '{ ... }' or quotes from a SPICE expression token. */
std::string strip_braces(std::string s) {
    s = trim(s);
    if (s.size() >= 2u && ((s.front() == '{' && s.back() == '}') || (s.front() == '\'' && s.back() == '\''))) {
        return trim(s.substr(1u, s.size() - 2u));
    }
    return s;
}

/* Lower E/G VALUE/VOL/CUR, TABLE, or POLY(n), and F/H POLY(n) to compiled autodiff BehavioralSourceSpec. */
Diagnostic try_elaborate_behavioral_controlled_source(
    char prefix,
    const std::string& elem_id,
    std::size_t line_no,
    const std::vector<std::string>& tokens,
    const std::string& scope_prefix,
    const PortMap& port_map,
    const ParamMap& params,
    ElaboratorState& state,
    bool& handled) {
    handled = false;
    if (tokens.size() < 4u) return Diagnostic::success();
    const bool is_voltage = (prefix == 'E' || prefix == 'H');
    const bool is_current_ctrl = (prefix == 'F' || prefix == 'H');
    const std::string t3_low = to_lower(tokens[3]);

    /* 1. POLY(n) or POLY (n) */
    if (!is_current_ctrl || t3_low.rfind("poly", 0) == 0) {
        if (t3_low.rfind("poly", 0) == 0) {
            handled = true;
            int dim = 1;
            std::size_t idx = 4u;
            const std::size_t lp = t3_low.find('(');
            if (lp != std::string::npos) {
                const std::size_t rp = t3_low.find(')', lp + 1u);
                if (rp == std::string::npos) {
                    return line_err(line_no, StatusCode::InvalidArgument, "unterminated POLY(n)");
                }
                double dv = 1.0;
                if (auto d = eval_value(line_no, tokens[3].substr(lp + 1u, rp - lp - 1u), params, dv); !d.ok()) return d;
                dim = static_cast<int>(std::llround(dv));
            } else if (idx < tokens.size() && !tokens[idx].empty() && tokens[idx].front() == '(' && tokens[idx].back() == ')') {
                double dv = 1.0;
                if (auto d = eval_value(line_no, tokens[idx].substr(1u, tokens[idx].size() - 2u), params, dv); !d.ok()) return d;
                dim = static_cast<int>(std::llround(dv));
                ++idx;
            }
            if (dim < 1 || dim > 8) {
                return line_err(line_no, StatusCode::InvalidArgument, "POLY dimension must be in 1..8");
            }
            std::vector<std::string> vars;
            vars.reserve(static_cast<std::size_t>(dim));
            if (is_current_ctrl) {
                if (idx + static_cast<std::size_t>(dim) > tokens.size()) {
                    return line_err(line_no, StatusCode::InvalidArgument, "POLY missing controlling voltage source(s)");
                }
                for (int k = 0; k < dim; ++k) {
                    vars.push_back("i(" + ElaboratorState::scoped_id(tokens[idx++], scope_prefix) + ")");
                }
            } else {
                if (idx + static_cast<std::size_t>(dim) * 2u > tokens.size()) {
                    return line_err(line_no, StatusCode::InvalidArgument, "POLY missing controlling node pair(s)");
                }
                for (int k = 0; k < dim; ++k) {
                    const NodeId cp = state.resolve_node(tokens[idx++], scope_prefix, port_map);
                    const NodeId cn = state.resolve_node(tokens[idx++], scope_prefix, port_map);
                    vars.push_back("v(" + state.circuit.nodes[cp.value] + "," + state.circuit.nodes[cn.value] + ")");
                }
            }
            std::vector<double> coeffs;
            while (idx < tokens.size()) {
                double c = 0.0;
                if (auto d = eval_value(line_no, tokens[idx++], params, c); !d.ok()) return d;
                coeffs.push_back(c);
            }
            if (coeffs.empty()) {
                return line_err(line_no, StatusCode::InvalidArgument, "POLY requires at least one coefficient");
            }
            state.circuit.elements.push_back(core::BehavioralSourceSpec{
                elem_id,
                state.resolve_node(tokens[1], scope_prefix, port_map),
                state.resolve_node(tokens[2], scope_prefix, port_map),
                is_voltage,
                build_poly_expr(vars, coeffs)});
            return Diagnostic::success();
        }
    }

    if (is_current_ctrl) return Diagnostic::success();

    /* Peel off optional trailing multiplier/temperature clauses (e.g. G 3 0 cur='v(2,0)*0.02' M=10). */
    auto is_ge_opt = [](const std::string& tok) -> bool {
        const std::size_t eq = tok.find('=');
        if (eq == std::string::npos) return false;
        const std::string k = to_lower(tok.substr(0, eq));
        return k == "m" || k == "mult" || k == "mfactor" || k == "tc1" || k == "tc2" ||
               k == "temp" || k == "dtemp" || k == "tnom" || k == "tref" ||
               k == "smoothbsrc" || k == "rcconst";
    };
    std::size_t opt_start = tokens.size();
    while (opt_start > 4u && is_ge_opt(tokens[opt_start - 1u])) {
        --opt_start;
    }
    double ge_mult = 1.0, ge_tc1 = 0.0, ge_tc2 = 0.0;
    double ge_tnom = state.options.tnom_c, ge_temp = state.options.temperature_c;
    for (std::size_t oi = opt_start; oi < tokens.size(); ++oi) {
        const std::size_t oeq = tokens[oi].find('=');
        const std::string ok = to_lower(tokens[oi].substr(0, oeq));
        double ov = 0.0;
        if (auto d = eval_value(line_no, tokens[oi].substr(oeq + 1u), params, ov); !d.ok()) return d;
        if (ok == "m" || ok == "mult" || ok == "mfactor") ge_mult *= ov;
        else if (ok == "tc1") ge_tc1 = ov;
        else if (ok == "tc2") ge_tc2 = ov;
        else if (ok == "tnom" || ok == "tref") ge_tnom = ov;
        else if (ok == "temp") ge_temp = ov;
        else if (ok == "dtemp") ge_temp = state.options.temperature_c + ov;
    }
    const double ge_dt = ge_temp - ge_tnom;
    const double scale_fac = ge_mult * (1.0 + ge_tc1 * ge_dt + ge_tc2 * ge_dt * ge_dt);

    /* Rejoin tail tokens from index 3 for VALUE={...} / VOL={...} / CUR={...} / TABLE ... */
    std::string tail;
    for (std::size_t i = 3u; i < opt_start; ++i) {
        if (i > 3u) tail.push_back(' ');
        tail += tokens[i];
    }
    const std::string tail_low = to_lower(tail);

    /* 2. VALUE = {expr} / VOL = {expr} / CUR = {expr} */
    auto match_value_kw = [&](const std::string& kw, std::string& out_rhs) -> bool {
        if (tail_low.rfind(kw, 0) != 0) return false;
        std::size_t pos = kw.size();
        while (pos < tail.size() && std::isspace(static_cast<unsigned char>(tail[pos]))) ++pos;
        if (pos < tail.size() && tail[pos] == '=') {
            ++pos;
            out_rhs = strip_braces(tail.substr(pos));
            return true;
        }
        if (pos < tail.size() && tail[pos] == '{') {
            out_rhs = strip_braces(tail.substr(pos));
            return true;
        }
        return false;
    };

    std::string rhs;
    if (match_value_kw("value", rhs) || match_value_kw("vol", rhs) || match_value_kw("cur", rhs)) {
        handled = true;
        if (rhs.empty()) {
            return line_err(line_no, StatusCode::InvalidArgument, "empty VALUE expression on controlled source");
        }
        rhs = state.rewrite_behavioral_expr(rhs, scope_prefix, port_map, &params);
        if (std::abs(scale_fac - 1.0) > 1.0e-15) {
            std::ostringstream oss;
            oss << std::setprecision(17) << scale_fac;
            rhs = "(" + rhs + ")*(" + oss.str() + ")";
        }
        state.circuit.elements.push_back(core::BehavioralSourceSpec{
            elem_id,
            state.resolve_node(tokens[1], scope_prefix, port_map),
            state.resolve_node(tokens[2], scope_prefix, port_map),
            is_voltage,
            std::move(rhs)});
        return Diagnostic::success();
    }

    /* 3. TABLE {expr} = (x0,y0) (x1,y1) ...  OR  nc+ nc- TABLE = (x0,y0) ... */
    if (t3_low == "table" || t3_low.rfind("table=", 0) == 0 ||
        (tokens.size() >= 6u && (to_lower(tokens[5]) == "table" || to_lower(tokens[5]).rfind("table=", 0) == 0))) {
        handled = true;
        std::string ctrl_expr;
        std::string pts_raw;
        if (tokens.size() >= 6u && (to_lower(tokens[5]) == "table" || to_lower(tokens[5]).rfind("table=", 0) == 0)) {
            /* Form: E1 out 0 nc+ nc- TABLE = (x0,y0) (x1,y1) ... */
            const NodeId cp = state.resolve_node(tokens[3], scope_prefix, port_map);
            const NodeId cn = state.resolve_node(tokens[4], scope_prefix, port_map);
            ctrl_expr = "v(" + state.circuit.nodes[cp.value] + "," + state.circuit.nodes[cn.value] + ")";
            std::string rest;
            for (std::size_t i = 5u; i < tokens.size(); ++i) {
                if (i > 5u) rest.push_back(' ');
                rest += tokens[i];
            }
            const std::size_t eq = rest.find('=');
            pts_raw = (eq != std::string::npos) ? rest.substr(eq + 1u) : rest.substr(5u);
        } else {
            /* Form: E1 out 0 TABLE {expr} = (x0,y0) (x1,y1) ... */
            const std::size_t eq = tail.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "TABLE source requires '=' before (x,y) pairs");
            }
            ctrl_expr = strip_braces(tail.substr(5u, eq - 5u));
            ctrl_expr = state.rewrite_behavioral_expr(ctrl_expr, scope_prefix, port_map, &params);
            pts_raw = tail.substr(eq + 1u);
        }
        /* Parse (x,y) pairs from pts_raw, evaluating any .PARAM expressions. */
        std::string cleaned = pts_raw;
        for (char& ch : cleaned) {
            if (ch == '(' || ch == ')' || ch == ',') ch = ' ';
        }
        const auto ptoks = tokenize_spice_line(cleaned);
        if (ptoks.size() < 2u || (ptoks.size() % 2u) != 0u) {
            return line_err(line_no, StatusCode::InvalidArgument, "TABLE requires an even number of (x,y) coordinate values");
        }
        std::ostringstream oss;
        oss << std::setprecision(17) << "table(" << ctrl_expr;
        for (const auto& pt : ptoks) {
            double v = 0.0;
            if (auto d = eval_value(line_no, pt, params, v); !d.ok()) return d;
            oss << ", " << v;
        }
        oss << ")";
        state.circuit.elements.push_back(core::BehavioralSourceSpec{
            elem_id,
            state.resolve_node(tokens[1], scope_prefix, port_map),
            state.resolve_node(tokens[2], scope_prefix, port_map),
            is_voltage,
            oss.str()});
        return Diagnostic::success();
    }

    auto subst_laplace_params = [&](const std::string& raw_s) -> std::string {
        static const std::unordered_set<std::string_view> kLaplaceReserved = {
            "s", "pi", "j", "i", "w", "omega", "f", "freq",
            "sqrt", "exp", "log", "ln", "log10", "sin", "cos", "tan",
            "sinh", "cosh", "tanh", "abs", "pow"
        };
        std::string out;
        out.reserve(raw_s.size());
        std::size_t i = 0;
        while (i < raw_s.size()) {
            const unsigned char ch = static_cast<unsigned char>(raw_s[i]);
            if (std::isdigit(ch) || (ch == '.' && i + 1u < raw_s.size() && std::isdigit(static_cast<unsigned char>(raw_s[i + 1u])))) {
                /* Preserve numeric literals and SPICE suffixes untouched (e.g. 1k, 2.5meg, 1e-3). */
                const std::size_t st = i;
                while (i < raw_s.size() && (std::isdigit(static_cast<unsigned char>(raw_s[i])) || raw_s[i] == '.')) ++i;
                if (i < raw_s.size() && (raw_s[i] == 'e' || raw_s[i] == 'E')) {
                    ++i;
                    if (i < raw_s.size() && (raw_s[i] == '+' || raw_s[i] == '-')) ++i;
                    while (i < raw_s.size() && std::isdigit(static_cast<unsigned char>(raw_s[i]))) ++i;
                }
                while (i < raw_s.size() && std::isalpha(static_cast<unsigned char>(raw_s[i]))) ++i;
                out.append(raw_s, st, i - st);
                continue;
            }
            if (std::isalpha(ch) || ch == '_') {
                const std::size_t st = i;
                while (i < raw_s.size() && (std::isalnum(static_cast<unsigned char>(raw_s[i])) || raw_s[i] == '_')) ++i;
                const std::string id = raw_s.substr(st, i - st);
                const std::string low = to_lower(id);
                if (kLaplaceReserved.find(low) == kLaplaceReserved.end()) {
                    if (const auto pit = params.find(low); pit != params.end()) {
                        std::ostringstream oss;
                        oss << std::setprecision(17) << "(" << pit->second << ")";
                        out += oss.str();
                        continue;
                    }
                }
                out += id;
                continue;
            }
            out.push_back(raw_s[i++]);
        }
        return out;
    };

    /* 4. LAPLACE {ctrl} = {H(s)}  OR  nc+ nc- LAPLACE [=] {H(s)} */
    const bool laplace_at_5 =
        (tokens.size() >= 6u && (to_lower(tokens[5]) == "laplace" || to_lower(tokens[5]).rfind("laplace=", 0) == 0));
    if (t3_low == "laplace" || t3_low.rfind("laplace=", 0) == 0 || laplace_at_5) {
        handled = true;
        core::LaplaceSourceSpec spec{};
        spec.id = elem_id;
        spec.p = state.resolve_node(tokens[1], scope_prefix, port_map);
        spec.n = state.resolve_node(tokens[2], scope_prefix, port_map);
        spec.is_voltage = is_voltage;
        spec.is_freq_table = false;

        std::string h_raw;
        if (laplace_at_5) {
            spec.cp = state.resolve_node(tokens[3], scope_prefix, port_map);
            spec.cn = state.resolve_node(tokens[4], scope_prefix, port_map);
            std::string rest;
            for (std::size_t i = 5u; i < tokens.size(); ++i) {
                if (i > 5u) rest.push_back(' ');
                rest += tokens[i];
            }
            const std::size_t eq = rest.find('=');
            h_raw = trim((eq != std::string::npos) ? rest.substr(eq + 1u) : rest.substr(7u));
        } else {
            const std::size_t eq = tail.find('=');
            std::string ctrl_raw;
            if (eq != std::string::npos) {
                ctrl_raw = trim(tail.substr(7u, eq - 7u));
                h_raw = trim(tail.substr(eq + 1u));
            } else if (tokens.size() >= 6u) {
                ctrl_raw = tokens[4];
                for (std::size_t i = 5u; i < tokens.size(); ++i) {
                    if (i > 5u) h_raw.push_back(' ');
                    h_raw += tokens[i];
                }
            } else {
                return line_err(line_no, StatusCode::InvalidArgument, "LAPLACE source requires control expression and H(s)");
            }
            ctrl_raw = strip_braces(ctrl_raw);
            if (ctrl_raw.empty()) {
                return line_err(line_no, StatusCode::InvalidArgument, "LAPLACE source missing control expression");
            }
            spec.ctrl_expression = state.rewrite_behavioral_expr(ctrl_raw, scope_prefix, port_map, &params);
        }
        h_raw = strip_braces(h_raw);
        while (h_raw.size() >= 2u && ((h_raw.front() == '\'' && h_raw.back() == '\'') ||
                                      (h_raw.front() == '"' && h_raw.back() == '"'))) {
            h_raw = trim(h_raw.substr(1u, h_raw.size() - 2u));
        }
        if (h_raw.empty()) {
            return line_err(line_no, StatusCode::InvalidArgument, "LAPLACE source has empty H(s) expression");
        }
        spec.laplace_expression = subst_laplace_params(h_raw);
        state.circuit.elements.push_back(std::move(spec));
        return Diagnostic::success();
    }

    /* 5. FREQ {ctrl} = [DB|MAG|R_I] (f0, v1, v2) ...  OR  nc+ nc- FREQ [=] [DB|MAG|R_I] (f0, v1, v2) ... */
    const bool freq_at_5 =
        (tokens.size() >= 6u && (to_lower(tokens[5]) == "freq" || to_lower(tokens[5]).rfind("freq=", 0) == 0));
    if (t3_low == "freq" || t3_low.rfind("freq=", 0) == 0 || freq_at_5) {
        handled = true;
        core::LaplaceSourceSpec spec{};
        spec.id = elem_id;
        spec.p = state.resolve_node(tokens[1], scope_prefix, port_map);
        spec.n = state.resolve_node(tokens[2], scope_prefix, port_map);
        spec.is_voltage = is_voltage;
        spec.is_freq_table = true;
        spec.freq_format = core::FreqTableFormat::DbDeg;

        std::string pts_raw;
        if (freq_at_5) {
            spec.cp = state.resolve_node(tokens[3], scope_prefix, port_map);
            spec.cn = state.resolve_node(tokens[4], scope_prefix, port_map);
            std::string rest;
            for (std::size_t i = 5u; i < tokens.size(); ++i) {
                if (i > 5u) rest.push_back(' ');
                rest += tokens[i];
            }
            const std::size_t eq = rest.find('=');
            pts_raw = trim((eq != std::string::npos) ? rest.substr(eq + 1u) : rest.substr(4u));
        } else {
            const std::size_t eq = tail.find('=');
            if (eq == std::string::npos) {
                return line_err(line_no, StatusCode::InvalidArgument, "FREQ source requires '=' before (f, v1, v2) points");
            }
            const std::string ctrl_raw = strip_braces(tail.substr(4u, eq - 4u));
            if (ctrl_raw.empty()) {
                return line_err(line_no, StatusCode::InvalidArgument, "FREQ source missing control expression");
            }
            spec.ctrl_expression = state.rewrite_behavioral_expr(ctrl_raw, scope_prefix, port_map, &params);
            pts_raw = trim(tail.substr(eq + 1u));
        }

        std::string cleaned = pts_raw;
        for (char& ch : cleaned) {
            if (ch == '(' || ch == ')' || ch == ',') ch = ' ';
        }
        const auto ptoks = tokenize_spice_line(cleaned);
        std::size_t start_idx = 0u;
        if (!ptoks.empty()) {
            const std::string fmt = to_lower(ptoks[0]);
            if (fmt == "db" || fmt == "db_deg") {
                spec.freq_format = core::FreqTableFormat::DbDeg;
                start_idx = 1u;
            } else if (fmt == "mag" || fmt == "mag_deg") {
                spec.freq_format = core::FreqTableFormat::MagDeg;
                start_idx = 1u;
            } else if (fmt == "r_i" || fmt == "ri" || fmt == "real_imag") {
                spec.freq_format = core::FreqTableFormat::RealImag;
                start_idx = 1u;
            }
        }
        const std::size_t rem = ptoks.size() - start_idx;
        if (rem < 3u || (rem % 3u) != 0u) {
            return line_err(line_no, StatusCode::InvalidArgument, "FREQ table requires (freq, val1, val2) triples");
        }
        for (std::size_t i = start_idx; i + 2u < ptoks.size(); i += 3u) {
            double f = 0.0, v1 = 0.0, v2 = 0.0;
            if (auto d = eval_value(line_no, ptoks[i], params, f); !d.ok()) return d;
            if (auto d = eval_value(line_no, ptoks[i + 1u], params, v1); !d.ok()) return d;
            if (auto d = eval_value(line_no, ptoks[i + 2u], params, v2); !d.ok()) return d;
            spec.freq_points.push_back(core::FreqTablePoint{f, v1, v2});
        }
        state.circuit.elements.push_back(std::move(spec));
        return Diagnostic::success();
    }

    return Diagnostic::success();
}

bool is_xyce_dig_gate_name(const std::string& g) noexcept {
    return g == "buf" || g == "inv" || g == "not" ||
           g == "and" || g == "nand" || g == "or" || g == "nor" ||
           g == "xor" || g == "xnor" || g == "nxor";
}

Diagnostic elaborate_xyce_dig_gate(
    std::size_t line_no,
    const std::string& elem_id,
    const std::string& gate_low,
    const std::string& dpwr_tok,
    const std::string& dgnd_tok,
    const std::vector<std::string>& in_toks,
    const std::string& out_tok,
    const XyceDigParams& dp,
    const std::string& scope_prefix,
    const PortMap& port_map,
    ElaboratorState& state) {
    if (in_toks.empty()) {
        return line_err(line_no, StatusCode::InvalidArgument, "Xyce digital gate requires at least one input");
    }
    auto node_v_ref = [&](NodeId nid) -> std::string {
        if (nid.value == 0u) return "0";
        return "v(" + state.circuit.nodes[nid.value] + ")";
    };
    const std::string dpwr_name = state.resolve_node_name(dpwr_tok, scope_prefix, port_map);
    const std::string dgnd_name = state.resolve_node_name(dgnd_tok, scope_prefix, port_map);
    const std::string dpwr_low = to_lower(dpwr_name);
    const std::string dgnd_low = to_lower(dgnd_name);
    const NodeId n_gnd = (dgnd_low.rfind("$g_dgnd", 0u) == 0u || dgnd_low.rfind("$g_gnd", 0u) == 0u)
                             ? NodeId{0u}
                             : state.circuit.get_or_add_node(dgnd_name);
    const NodeId n_pwr = state.circuit.get_or_add_node(dpwr_name);
    if (dpwr_low.rfind("$g_dpwr", 0u) == 0u && n_pwr.value != 0u) {
        const std::string pwr_src_id = "__pspice_pwr_" + dpwr_low;
        bool has_pwr_src = false;
        for (const auto& el : state.circuit.elements) {
            if (to_lower(core::element_id(el)) == pwr_src_id) {
                has_pwr_src = true;
                break;
            }
        }
        if (!has_pwr_src) {
            const double v_rail = (dpwr_low.find("3v") != std::string::npos) ? 3.3 : 5.0;
            state.circuit.elements.push_back(
                core::VoltageSourceSpec{pwr_src_id, n_pwr, NodeId{0u}, v_rail, {0.0, 0.0}, std::nullopt});
        }
    }
    const std::string v_pwr = node_v_ref(n_pwr);
    const std::string v_gnd = node_v_ref(n_gnd);
    const std::string v_span = "max(0.1,(" + v_pwr + "-" + v_gnd + "))";

    std::vector<std::string> u_in;
    u_in.reserve(in_toks.size());
    for (std::size_t k = 0u; k < in_toks.size(); ++k) {
        const NodeId nid = state.resolve_node(in_toks[k], scope_prefix, port_map);
        u_in.push_back("((" + node_v_ref(nid) + "-" + v_gnd + ")/" + v_span + ")");
        if (nid.value != n_gnd.value) {
            if (dp.rload_ohms > 0.0) {
                state.circuit.elements.push_back(core::ResistorSpec{
                    elem_id + "_rin" + std::to_string(k), nid, n_gnd, dp.rload_ohms});
            }
            if (dp.cload_f > 0.0) {
                state.circuit.elements.push_back(core::CapacitorSpec{
                    elem_id + "_cin" + std::to_string(k), nid, n_gnd, dp.cload_f, std::nullopt});
            }
        }
    }

    std::string y_expr;
    if (gate_low == "and" || gate_low == "nand") {
        std::string prod = u_in[0];
        for (std::size_t k = 1u; k < u_in.size(); ++k) prod = "(" + prod + "*" + u_in[k] + ")";
        y_expr = (gate_low == "nand")
                     ? ("0.5*(1.0-tanh(10.0*(" + prod + "-0.5)))")
                     : ("0.5*(1.0+tanh(10.0*(" + prod + "-0.5)))");
    } else if (gate_low == "or" || gate_low == "nor") {
        std::string sum = u_in[0];
        for (std::size_t k = 1u; k < u_in.size(); ++k) sum = "(" + sum + "+" + u_in[k] + ")";
        y_expr = (gate_low == "nor")
                     ? ("0.5*(1.0-tanh(10.0*(" + sum + "-0.5)))")
                     : ("0.5*(1.0+tanh(10.0*(" + sum + "-0.5)))");
    } else if (gate_low == "xor" || gate_low == "xnor" || gate_low == "nxor") {
        std::string acc = u_in[0];
        for (std::size_t k = 1u; k < u_in.size(); ++k) {
            acc = "(" + acc + "+" + u_in[k] + "-2.0*" + acc + "*" + u_in[k] + ")";
        }
        y_expr = (gate_low == "xnor" || gate_low == "nxor")
                     ? ("0.5*(1.0-tanh(10.0*(" + acc + "-0.5)))")
                     : ("0.5*(1.0+tanh(10.0*(" + acc + "-0.5)))");
    } else if (gate_low == "inv" || gate_low == "not") {
        y_expr = "0.5*(1.0-tanh(10.0*(" + u_in[0] + "-0.5)))";
    } else {
        y_expr = "0.5*(1.0+tanh(10.0*(" + u_in[0] + "-0.5)))";
    }

    const std::string out_expr = "(" + v_gnd + "+" + v_span + "*(" + y_expr + "))";
    const NodeId n_out = state.resolve_node(out_tok, scope_prefix, port_map);
    const double tau_s = std::max(1.0e-11, (dp.delay_s + 0.5 * (dp.s0tsw_s + dp.s1tsw_s)) / 0.6931471805599453);
    const NodeId n_drv = state.circuit.get_or_add_node(elem_id + "_dig_drv");
    state.circuit.elements.push_back(core::BehavioralSourceSpec{
        elem_id + "_dig_b", n_drv, NodeId{0}, true, out_expr});
    state.circuit.elements.push_back(core::ResistorSpec{
        elem_id + "_dig_r", n_drv, n_out, 1.0});
    state.circuit.elements.push_back(core::CapacitorSpec{
        elem_id + "_dig_c", n_out, NodeId{0}, tau_s, std::nullopt});
    return Diagnostic::success();
}

Diagnostic elaborate_element_line(
    const LogicalLine& line,
    const std::vector<std::string>& tokens,
    const std::string& scope_prefix,
    const PortMap& port_map,
    const ParamMap& params,
    ElaboratorState& state) {
    const std::string& raw_name = tokens[0];
    const char prefix = static_cast<char>(std::toupper(static_cast<unsigned char>(raw_name[0])));
    const std::string elem_id = ElaboratorState::scoped_id(raw_name, scope_prefix);

    auto req_tokens = [&](std::size_t min_n, const char* kind) -> Diagnostic {
        if (tokens.size() < min_n) {
            return line_err(line.line_no, StatusCode::InvalidArgument,
                            std::string(kind) + " '" + raw_name + "' has too few tokens");
        }
        return Diagnostic::success();
    };

    switch (prefix) {
        case 'R': {
            if (auto d = req_tokens(4u, "Resistor"); !d.ok()) return d;
            const NodeId np = state.resolve_node(tokens[1], scope_prefix, port_map);
            const NodeId nn = state.resolve_node(tokens[2], scope_prefix, port_map);

            /* Behavioral resistor form: R1 a b R={expr} [tc1=...] [tc2=...] [tnom=...] [temp=...] [dtemp=...] [m=...] */
            auto is_behav_r_opt = [](const std::string& tok) -> bool {
                const std::string low = to_lower(tok);
                if (low == "noiseless") return true;
                const std::size_t eq = low.find('=');
                if (eq == std::string::npos) return false;
                const std::string k = low.substr(0, eq);
                return k == "tc" || k == "tc1" || k == "tc2" || k == "tnom" || k == "tref" ||
                       k == "temp" || k == "dtemp" || k == "m" || k == "mult" || k == "mfactor" ||
                       k == "scale" || k == "noisy" || k == "noise";
            };
            std::size_t behav_opt_start = tokens.size();
            while (behav_opt_start > 4u && is_behav_r_opt(tokens[behav_opt_start - 1u])) {
                --behav_opt_start;
            }
            std::string tail_r;
            for (std::size_t i = 3u; i < behav_opt_start; ++i) {
                if (i > 3u) tail_r.push_back(' ');
                tail_r += tokens[i];
            }
            const std::string tail_r_trim = trim(tail_r);
            const std::string tail_r_low = to_lower(tail_r_trim);
            bool is_behav_r_eq = false;
            std::string rexpr_raw;
            if (!tail_r_low.empty() && tail_r_low[0] == 'r') {
                std::size_t eq_p = 1u;
                while (eq_p < tail_r_low.size() && std::isspace(static_cast<unsigned char>(tail_r_low[eq_p]))) ++eq_p;
                if (eq_p < tail_r_low.size() && tail_r_low[eq_p] == '=') {
                    is_behav_r_eq = true;
                    rexpr_raw = trim(tail_r_trim.substr(eq_p + 1u));
                }
            }
            if (is_behav_r_eq) {
                /* If tokens[3] is simple constant R=<val> accompanied by trailing resistor options
                 * (e.g. R1 a b R=1k TC1=1e-3 DTEMP=25 NOISELESS), let the standard parser below handle it. */
                double const_r_tok3 = 0.0;
                const std::size_t eq3 = tokens[3].find('=');
                const bool simple_r_eq_with_opts =
                    (tokens.size() > 4u && eq3 != std::string::npos && to_lower(tokens[3].substr(0, eq3)) == "r" &&
                     eval_value(line.line_no, tokens[3].substr(eq3 + 1u), params, const_r_tok3).ok());
                if (!simple_r_eq_with_opts) {
                    double b_tc1 = 0.0, b_tc2 = 0.0, b_tnom = state.options.tnom_c;
                    double b_temp = state.options.temperature_c;
                    double b_mult = 1.0, b_scale = 1.0;
                    for (std::size_t oi = behav_opt_start; oi < tokens.size(); ++oi) {
                        const std::string olow = to_lower(tokens[oi]);
                        if (olow == "noiseless") continue;
                        const std::size_t oeq = tokens[oi].find('=');
                        const std::string ok = to_lower(tokens[oi].substr(0, oeq));
                        const std::string ovs = tokens[oi].substr(oeq + 1u);
                        if (ok == "tc") {
                            const std::size_t comma = ovs.find(',');
                            if (comma == std::string::npos) {
                                if (auto d = eval_value(line.line_no, ovs, params, b_tc1); !d.ok()) return d;
                            } else {
                                if (auto d = eval_value(line.line_no, ovs.substr(0, comma), params, b_tc1); !d.ok()) return d;
                                if (auto d = eval_value(line.line_no, ovs.substr(comma + 1u), params, b_tc2); !d.ok()) return d;
                            }
                            continue;
                        }
                        double ov = 0.0;
                        if (auto d = eval_value(line.line_no, ovs, params, ov); !d.ok()) return d;
                        if (ok == "tc1") b_tc1 = ov;
                        else if (ok == "tc2") b_tc2 = ov;
                        else if (ok == "tnom" || ok == "tref") b_tnom = ov;
                        else if (ok == "temp") b_temp = ov;
                        else if (ok == "dtemp") b_temp = state.options.temperature_c + ov;
                        else if (ok == "m" || ok == "mult" || ok == "mfactor") b_mult *= ov;
                        else if (ok == "scale") b_scale = ov;
                    }
                    if (b_mult <= 0.0 || b_scale <= 0.0) {
                        return line_err(line.line_no, StatusCode::InvalidArgument, "invalid behavioral resistor multiplier/scale");
                    }
                    const double b_dt = b_temp - b_tnom;
                    const double b_tfac = (1.0 + b_tc1 * b_dt + b_tc2 * b_dt * b_dt) * b_scale / b_mult;

                    std::string rexpr = strip_braces(rexpr_raw);
                    while (rexpr.size() >= 2u && rexpr.front() == '\'' && rexpr.back() == '\'') {
                        rexpr = trim(rexpr.substr(1u, rexpr.size() - 2u));
                    }
                    double const_r = 0.0;
                    if (eval_value(line.line_no, rexpr, params, const_r).ok()) {
                        const double eff_ohms = const_r * b_tfac;
                        if (eff_ohms == 0.0) {
                            if (np.value != nn.value) {
                                state.circuit.elements.push_back(core::VoltageSourceSpec{
                                    elem_id, np, nn, 0.0, {0.0, 0.0}, std::nullopt});
                            }
                            return Diagnostic::success();
                        }
                        state.circuit.elements.push_back(core::ResistorSpec{elem_id, np, nn, eff_ohms});
                        return Diagnostic::success();
                    }
                    rexpr = state.rewrite_behavioral_expr(rexpr, scope_prefix, port_map, &params);
                    std::string denom = "(" + rexpr + ")";
                    if (std::abs(b_tfac - 1.0) > 1.0e-15) {
                        std::ostringstream oss;
                        oss << std::setprecision(17) << b_tfac;
                        denom = "((" + rexpr + ")*(" + oss.str() + "))";
                    }
                    const std::string b_expr =
                        "(v(" + state.circuit.nodes[np.value] + "," + state.circuit.nodes[nn.value] + "))/" + denom;
                    state.circuit.elements.push_back(core::BehavioralSourceSpec{elem_id, np, nn, false, b_expr});
                    return Diagnostic::success();
                }
            }

            /* Standard resistor with optional model, TC1/TC2/TNOM/TEMP, M/MULT/MFACTOR, SCALE, L/W */
            PassiveModelParams mp{};
            mp.tnom_c = state.options.tnom_c;
            bool has_model = false;
            std::size_t opt_idx = 4u;
            double ohms = 0.0;
            bool has_ohms = false;

            const auto mit3 = state.models.find(to_lower(tokens[3]));
            if (mit3 != state.models.end() && mit3->second.kind == ModelDef::Kind::Resistor) {
                mp = mit3->second.passive_params;
                has_model = true;
                opt_idx = 4u;
            } else if (tokens[3].find('=') != std::string::npos) {
                /* Keyword-first resistor e.g. R1 a b R=1k TC1=1e-3 */
                opt_idx = 3u;
            } else {
                const auto eval_d = eval_value(line.line_no, tokens[3], params, ohms);
                if (!eval_d.ok()) {
                    /* Bare quoted/braced node-dependent resistor expression: R1 a b '1k*(1+0.1*v(a,b))' */
                    const std::string t3 = trim(tokens[3]);
                    const std::string t3_low = to_lower(t3);
                    const bool looks_signal_dep =
                        t3_low.find("v(") != std::string::npos || t3_low.find("i(") != std::string::npos ||
                        t3_low.find("time") != std::string::npos;
                    if (looks_signal_dep && t3.size() >= 2u &&
                        ((t3.front() == '\'' && t3.back() == '\'') || (t3.front() == '{' && t3.back() == '}'))) {
                        double b_tc1 = 0.0, b_tc2 = 0.0, b_tnom = state.options.tnom_c;
                        double b_temp = state.options.temperature_c, b_mult = 1.0, b_scale = 1.0;
                        for (std::size_t oi = 4u; oi < tokens.size(); ++oi) {
                            const std::string olow = to_lower(tokens[oi]);
                            if (olow == "noiseless") continue;
                            const std::size_t oeq = tokens[oi].find('=');
                            if (oeq == std::string::npos) continue;
                            const std::string ok = to_lower(tokens[oi].substr(0, oeq));
                            double ov = 0.0;
                            if (!eval_value(line.line_no, tokens[oi].substr(oeq + 1u), params, ov).ok()) continue;
                            if (ok == "tc1" || ok == "tc") b_tc1 = ov;
                            else if (ok == "tc2") b_tc2 = ov;
                            else if (ok == "tnom" || ok == "tref") b_tnom = ov;
                            else if (ok == "temp") b_temp = ov;
                            else if (ok == "dtemp") b_temp = state.options.temperature_c + ov;
                            else if (ok == "m" || ok == "mult" || ok == "mfactor") b_mult *= ov;
                            else if (ok == "scale") b_scale = ov;
                        }
                        const double b_dt = b_temp - b_tnom;
                        const double b_tfac = (1.0 + b_tc1 * b_dt + b_tc2 * b_dt * b_dt) * b_scale / std::max(1.0e-30, b_mult);
                        std::string rexpr = trim(t3.substr(1u, t3.size() - 2u));
                        rexpr = state.rewrite_behavioral_expr(rexpr, scope_prefix, port_map, &params);
                        std::string denom = "(" + rexpr + ")";
                        if (std::abs(b_tfac - 1.0) > 1.0e-15) {
                            std::ostringstream oss;
                            oss << std::setprecision(17) << b_tfac;
                            denom = "((" + rexpr + ")*(" + oss.str() + "))";
                        }
                        const std::string b_expr =
                            "(v(" + state.circuit.nodes[np.value] + "," + state.circuit.nodes[nn.value] + "))/" + denom;
                        state.circuit.elements.push_back(core::BehavioralSourceSpec{elem_id, np, nn, false, b_expr});
                        return Diagnostic::success();
                    }
                    return eval_d;
                }
                has_ohms = true;
                opt_idx = 4u;
                if (opt_idx < tokens.size()) {
                    const auto mit4 = state.models.find(to_lower(tokens[opt_idx]));
                    if (mit4 != state.models.end() && mit4->second.kind == ModelDef::Kind::Resistor) {
                        mp = mit4->second.passive_params;
                        has_model = true;
                        ++opt_idx;
                    }
                }
            }

            double tc1 = mp.tc1, tc2 = mp.tc2, tnom_c = mp.tnom_c;
            double tce = mp.tce;
            bool has_tce = mp.has_tce;
            double temp_c = state.options.temperature_c;
            double mult = 1.0, scale = 1.0;
            double ac_ohms_raw = 0.0;
            double geom_l = 0.0, geom_w = mp.defw, geom_a = 0.0;
            bool geom_w_set = false;
            bool noiseless = false;
            for (std::size_t i = opt_idx; i < tokens.size(); ++i) {
                const std::string tlow = to_lower(tokens[i]);
                if (tlow == "noiseless") {
                    noiseless = true;
                    continue;
                }
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    if (has_model && !has_ohms) {
                        if (auto d = eval_value(line.line_no, tokens[i], params, ohms); !d.ok()) return d;
                        has_ohms = true;
                        continue;
                    }
                    return line_err(line.line_no, StatusCode::InvalidArgument, "unexpected resistor option '" + tokens[i] + "'");
                }
                const std::string k = to_lower(tokens[i].substr(0, eq));
                const std::string vstr = tokens[i].substr(eq + 1u);
                if (k == "tc") {
                    const std::size_t comma = vstr.find(',');
                    if (comma == std::string::npos) {
                        if (auto d = eval_value(line.line_no, vstr, params, tc1); !d.ok()) return d;
                        if (i + 1u < tokens.size() && tokens[i + 1u].find('=') == std::string::npos) {
                            double tc2_v = 0.0;
                            if (eval_value(line.line_no, tokens[i + 1u], params, tc2_v).ok()) {
                                tc2 = tc2_v;
                                ++i;
                            }
                        }
                    } else {
                        if (auto d = eval_value(line.line_no, vstr.substr(0, comma), params, tc1); !d.ok()) return d;
                        if (auto d = eval_value(line.line_no, vstr.substr(comma + 1u), params, tc2); !d.ok()) return d;
                    }
                    continue;
                }
                double v = 0.0;
                if (auto d = eval_value(line.line_no, vstr, params, v); !d.ok()) return d;
                if (k == "tc1") tc1 = v;
                else if (k == "tc2") tc2 = v;
                else if (k == "tce") { tce = v; has_tce = true; }
                else if (k == "tnom" || k == "tref") tnom_c = v;
                else if (k == "temp" || k == "dtemp") temp_c = (k == "dtemp") ? (state.options.temperature_c + v) : v;
                else if (k == "m" || k == "mult" || k == "mfactor") mult *= v;
                else if (k == "scale") scale = v;
                else if (k == "l") geom_l = v * state.options.scale;
                else if (k == "w") { geom_w = v * state.options.scale; geom_w_set = true; }
                else if (k == "a" || k == "area") geom_a = v;
                else if (k == "r") { ohms = v; has_ohms = true; }
                else if (k == "noisy" || k == "noise") { noiseless = (v == 0.0); }
                else if (k == "ac") {
                    if (v <= 0.0) {
                        return line_err(line.line_no, StatusCode::InvalidArgument, "resistor AC resistance must be > 0");
                    }
                    ac_ohms_raw = v;
                } else if (k == "segments" || k == "b") {
                    /* Accepted for SPICE3f5 / SKY130 / IHP SG13G2 compatibility */
                } else {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "unexpected resistor option '" + tokens[i] + "'");
                }
            }
            (void)geom_w_set;
            if (!has_ohms) {
                if (has_model && mp.resistivity > 0.0 && geom_l > 0.0 && geom_a > 0.0) {
                    ohms = mp.resistivity * geom_l / geom_a;
                } else if (has_model && mp.rsh > 0.0 && geom_l > 0.0 && (geom_w - mp.narrow) > 0.0) {
                    ohms = mp.rsh * geom_l / (geom_w - mp.narrow);
                } else if (has_model && mp.default_value.has_value()) {
                    ohms = *mp.default_value;
                } else {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "resistor '" + raw_name + "' missing resistance value");
                }
            }
            if (mult <= 0.0 || scale <= 0.0) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "resistor m and scale must be > 0");
            }
            const double dt = temp_c - tnom_c;
            const double tfactor = has_tce ? std::pow(1.01, tce * dt) : (1.0 + tc1 * dt + tc2 * dt * dt);
            if (tfactor <= 0.0) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "resistor temperature scaling produced non-positive resistance");
            }
            const double eff_ohms = (ohms * scale * tfactor) / mult;
            if (eff_ohms == 0.0) {
                if (np.value != nn.value) {
                    state.circuit.elements.push_back(core::VoltageSourceSpec{
                        elem_id, np, nn, 0.0, {0.0, 0.0}, std::nullopt});
                }
                return Diagnostic::success();
            }
            /* Shorted subcircuit resistor (p == n, finite positive R, e.g. RPOT wiper tied to end): identically 0 A. */
            if (!scope_prefix.empty() && np.value == nn.value && std::isfinite(eff_ohms) && eff_ohms > 0.0) {
                return Diagnostic::success();
            }
            const double eff_ac_ohms = (ac_ohms_raw > 0.0) ? ((ac_ohms_raw * scale * tfactor) / mult) : 0.0;
            state.circuit.elements.push_back(core::ResistorSpec{elem_id, np, nn, eff_ohms, noiseless, eff_ac_ohms});
            return Diagnostic::success();
        }
        case 'C': {
            if (auto d = req_tokens(4u, "Capacitor"); !d.ok()) return d;
            const NodeId np = state.resolve_node(tokens[1], scope_prefix, port_map);
            const NodeId nn = state.resolve_node(tokens[2], scope_prefix, port_map);

            /* Behavioral capacitor forms: C1 a b C={expr}, C1 a b C='expr', C1 a b Q={expr}, C1 a b Q='expr' */
            std::string tail_c;
            for (std::size_t i = 3u; i < tokens.size(); ++i) {
                if (i > 3u) tail_c.push_back(' ');
                tail_c += tokens[i];
            }
            const std::string tail_c_trim = trim(tail_c);
            const std::string tail_c_low = to_lower(tail_c_trim);
            if (!tail_c_low.empty() && (tail_c_low[0] == 'c' || tail_c_low[0] == 'q')) {
                std::size_t eq_p = 1u;
                while (eq_p < tail_c_low.size() && std::isspace(static_cast<unsigned char>(tail_c_low[eq_p]))) ++eq_p;
                if (eq_p < tail_c_low.size() && tail_c_low[eq_p] == '=') {
                    const bool is_q = (tail_c_low[0] == 'q');
                    const std::string rhs_all = trim(tail_c_trim.substr(eq_p + 1u));
                    std::string expr_raw;
                    std::string rest_tail;
                    bool delimited = false;
                    if (!rhs_all.empty() && rhs_all[0] == '{') {
                        int depth = 0;
                        std::size_t close_p = std::string::npos;
                        for (std::size_t ci = 0u; ci < rhs_all.size(); ++ci) {
                            if (rhs_all[ci] == '{') ++depth;
                            else if (rhs_all[ci] == '}') {
                                --depth;
                                if (depth == 0) {
                                    close_p = ci;
                                    break;
                                }
                            }
                        }
                        if (close_p != std::string::npos) {
                            expr_raw = rhs_all.substr(0u, close_p + 1u);
                            rest_tail = trim(rhs_all.substr(close_p + 1u));
                            delimited = true;
                        }
                    } else if (!rhs_all.empty() && (rhs_all[0] == '\'' || rhs_all[0] == '"')) {
                        const char qch = rhs_all[0];
                        const std::size_t close_p = rhs_all.find(qch, 1u);
                        if (close_p != std::string::npos) {
                            expr_raw = rhs_all.substr(0u, close_p + 1u);
                            rest_tail = trim(rhs_all.substr(close_p + 1u));
                            delimited = true;
                        }
                    } else {
                        const std::size_t ws_p = rhs_all.find_first_of(" \t");
                        if (ws_p != std::string::npos) {
                            expr_raw = rhs_all.substr(0u, ws_p);
                            rest_tail = trim(rhs_all.substr(ws_p + 1u));
                        } else {
                            expr_raw = rhs_all;
                        }
                    }
                    if (!delimited && !rest_tail.empty()) {
                        const auto chk_toks = tokenize_spice_line(rest_tail);
                        bool all_kv = !chk_toks.empty();
                        for (const auto& t : chk_toks) {
                            if (t.find('=') == std::string::npos) {
                                all_kv = false;
                                break;
                            }
                        }
                        if (!all_kv) {
                            expr_raw = rhs_all;
                            rest_tail.clear();
                        }
                    }
                    if (expr_raw.empty()) expr_raw = rhs_all;

                    double tc1 = 0.0;
                    double tc2 = 0.0;
                    double m_mult = 1.0;
                    double inst_temp_c = state.options.temperature_c;
                    double inst_tnom_c = state.options.tnom_c;
                    double dtemp_c = 0.0;
                    if (!rest_tail.empty()) {
                        const auto mod_toks = tokenize_spice_line(rest_tail);
                        for (const auto& mt : mod_toks) {
                            const std::size_t meq = mt.find('=');
                            if (meq == std::string::npos) continue;
                            const std::string mk = to_lower(mt.substr(0, meq));
                            double mv = 0.0;
                            if (auto d = eval_value(line.line_no, mt.substr(meq + 1u), params, mv); !d.ok()) return d;
                            if (mk == "tc1" || mk == "tc") tc1 = mv;
                            else if (mk == "tc2") tc2 = mv;
                            else if (mk == "temp") inst_temp_c = mv;
                            else if (mk == "dtemp") dtemp_c = mv;
                            else if (mk == "tnom") inst_tnom_c = mv;
                            else if (mk == "m") m_mult *= mv;
                            else if (mk == "ic") {
                                /* Accepted initial condition modifier on behavioral capacitor. */
                            }
                        }
                    }
                    const double dt = (inst_temp_c + dtemp_c) - inst_tnom_c;
                    const double scale = m_mult * (1.0 + tc1 * dt + tc2 * dt * dt);

                    std::string expr = strip_braces(trim(expr_raw));
                    while (expr.size() >= 2u && ((expr.front() == '\'' && expr.back() == '\'') ||
                                                  (expr.front() == '"' && expr.back() == '"'))) {
                        expr = trim(expr.substr(1u, expr.size() - 2u));
                    }
                    if (!is_q) {
                        double const_c = 0.0;
                        if (eval_value(line.line_no, expr, params, const_c).ok()) {
                            state.circuit.elements.push_back(core::CapacitorSpec{elem_id, np, nn, const_c * scale, std::nullopt});
                            return Diagnostic::success();
                        }
                    }
                    expr = state.rewrite_behavioral_expr(expr, scope_prefix, port_map, &params);
                    if (std::abs(scale - 1.0) > 1.0e-15 && std::isfinite(scale)) {
                        std::ostringstream soss;
                        soss << std::setprecision(15) << "(" << expr << ")*(" << scale << ")";
                        expr = soss.str();
                    }
                    core::BehavioralSourceSpec bspec{};
                    bspec.id = elem_id;
                    bspec.p = np;
                    bspec.n = nn;
                    bspec.is_voltage = false;
                    bspec.expression = std::move(expr);
                    bspec.is_charge = is_q;
                    bspec.is_capacitance = !is_q;
                    state.circuit.elements.push_back(std::move(bspec));
                    return Diagnostic::success();
                }
            }

            PassiveModelParams mp{};
            mp.tnom_c = state.options.tnom_c;
            bool has_model = false;
            std::size_t opt_idx = 4u;
            double f = 0.0;
            bool has_f = false;
            const auto mit3 = state.models.find(to_lower(tokens[3]));
            if (mit3 != state.models.end() && mit3->second.kind == ModelDef::Kind::Capacitor) {
                mp = mit3->second.passive_params;
                has_model = true;
                opt_idx = 4u;
            } else {
                const auto eval_d = eval_value(line.line_no, tokens[3], params, f);
                if (!eval_d.ok()) {
                    const std::string t3 = trim(tokens[3]);
                    const std::string t3_low = to_lower(t3);
                    const bool looks_signal_dep =
                        t3_low.find("v(") != std::string::npos || t3_low.find("i(") != std::string::npos ||
                        t3_low.find("time") != std::string::npos;
                    if (looks_signal_dep && t3.size() >= 2u &&
                        ((t3.front() == '\'' && t3.back() == '\'') || (t3.front() == '{' && t3.back() == '}'))) {
                        std::string expr = trim(t3.substr(1u, t3.size() - 2u));
                        expr = state.rewrite_behavioral_expr(expr, scope_prefix, port_map, &params);
                        core::BehavioralSourceSpec bspec{};
                        bspec.id = elem_id;
                        bspec.p = np;
                        bspec.n = nn;
                        bspec.is_voltage = false;
                        bspec.expression = std::move(expr);
                        bspec.is_capacitance = true;
                        state.circuit.elements.push_back(std::move(bspec));
                        return Diagnostic::success();
                    }
                    return eval_d;
                }
                has_f = true;
                opt_idx = 4u;
                if (opt_idx < tokens.size()) {
                    const auto mit4 = state.models.find(to_lower(tokens[opt_idx]));
                    if (mit4 != state.models.end() && mit4->second.kind == ModelDef::Kind::Capacitor) {
                        mp = mit4->second.passive_params;
                        has_model = true;
                        ++opt_idx;
                    }
                }
            }
            std::optional<double> ic;
            double tc1 = mp.tc1, tc2 = mp.tc2, tnom_c = mp.tnom_c;
            double temp_c = state.options.temperature_c;
            double mult = 1.0, scale = 1.0;
            double geom_l = 0.0, geom_w = 0.0;
            double rser = 0.0, lser = 0.0, rpar = 0.0;
            for (std::size_t i = opt_idx; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    if (has_model && !has_f) {
                        if (auto d = eval_value(line.line_no, tokens[i], params, f); !d.ok()) return d;
                        has_f = true;
                        continue;
                    }
                    return line_err(line.line_no, StatusCode::InvalidArgument, "unexpected capacitor option '" + tokens[i] + "'");
                }
                const std::string k = to_lower(tokens[i].substr(0, eq));
                double v = 0.0;
                if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                if (k == "ic") ic = v;
                else if (k == "tc1" || k == "tc") {
                    tc1 = v;
                    if (k == "tc" && tokens[i].find(',') == std::string::npos && i + 1u < tokens.size() &&
                        tokens[i + 1u].find('=') == std::string::npos) {
                        double tc2_v = 0.0;
                        if (eval_value(line.line_no, tokens[i + 1u], params, tc2_v).ok()) {
                            tc2 = tc2_v;
                            ++i;
                        }
                    }
                } else if (k == "tc2") tc2 = v;
                else if (k == "tnom" || k == "tref") tnom_c = v;
                else if (k == "temp" || k == "dtemp") temp_c = (k == "dtemp") ? (state.options.temperature_c + v) : v;
                else if (k == "m" || k == "mult" || k == "mfactor") mult *= v;
                else if (k == "scale") scale = v;
                else if (k == "l") geom_l = v * state.options.scale;
                else if (k == "w") geom_w = v * state.options.scale;
                else if (k == "c") { f = v; has_f = true; }
                else if (k == "rser" || k == "esr") rser = v;
                else if (k == "lser" || k == "esl") lser = v;
                else if (k == "rpar") rpar = v;
                else if (k == "v" || k == "irms" || k == "rlshunt") {
                    /* Accepted LTspice/RSpice component rating metadata. */
                } else {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "unexpected capacitor option '" + tokens[i] + "'");
                }
            }
            if (!has_f) {
                if (has_model && geom_l > 0.0 && geom_w > 0.0 && (mp.cj > 0.0 || mp.cjsw > 0.0)) {
                    f = mp.cj * geom_l * geom_w + mp.cjsw * 2.0 * (geom_l + geom_w);
                } else {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "capacitor '" + raw_name + "' missing capacitance value");
                }
            }
            if (mult <= 0.0 || scale <= 0.0 || rser < 0.0 || lser < 0.0 || rpar < 0.0) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "invalid capacitor multiplier, scale, or parasitic value");
            }
            const double dt = temp_c - tnom_c;
            const double eff_f = f * scale * (1.0 + tc1 * dt + tc2 * dt * dt) * mult;
            /* Shorted 2-terminal capacitor (p == n, e.g. grounded subcircuit port): identically 0 A. */
            if (np.value == nn.value && std::isfinite(eff_f) && eff_f > 0.0) {
                return Diagnostic::success();
            }
            NodeId cap_p = np;
            if (rpar > 0.0) {
                state.circuit.elements.push_back(core::ResistorSpec{elem_id + "__rpar", np, nn, rpar / mult});
            }
            if (rser > 0.0) {
                const NodeId n_esr = state.circuit.get_or_add_node(to_lower(elem_id) + "__esr");
                state.circuit.elements.push_back(core::ResistorSpec{elem_id + "__rser", cap_p, n_esr, rser / mult});
                cap_p = n_esr;
            }
            if (lser > 0.0) {
                const NodeId n_esl = state.circuit.get_or_add_node(to_lower(elem_id) + "__esl");
                state.circuit.elements.push_back(core::InductorSpec{elem_id + "__lser", cap_p, n_esl, lser / mult, std::nullopt});
                cap_p = n_esl;
            }
            state.circuit.elements.push_back(core::CapacitorSpec{elem_id, cap_p, nn, eff_f, ic});
            return Diagnostic::success();
        }
        case 'L': {
            if (auto d = req_tokens(4u, "Inductor"); !d.ok()) return d;
            /* Behavioral nonlinear inductor: L1 p n Flux={expr} or L1 p n L={expr} (shorthand x -> i(L1)). */
            {
                std::string beh_expr;
                bool is_flux_expr = false;
                bool is_ind_expr = false;
                const std::string t3_low = to_lower(tokens[3]);
                if (t3_low.rfind("flux=", 0) == 0 || t3_low.rfind("l=", 0) == 0) {
                    is_flux_expr = (t3_low[0] == 'f');
                    is_ind_expr = !is_flux_expr;
                    const std::size_t eq = tokens[3].find('=');
                    beh_expr = tokens[3].substr(eq + 1u);
                } else if ((t3_low == "flux" || t3_low == "l") && tokens.size() >= 6u && tokens[4] == "=") {
                    is_flux_expr = (t3_low == "flux");
                    is_ind_expr = !is_flux_expr;
                    beh_expr = tokens[5];
                }
                if (is_flux_expr || is_ind_expr) {
                    beh_expr = strip_braces(beh_expr);
                    while (beh_expr.size() >= 2u && ((beh_expr.front() == '\'' && beh_expr.back() == '\'') ||
                                                     (beh_expr.front() == '"' && beh_expr.back() == '"'))) {
                        beh_expr = trim(beh_expr.substr(1u, beh_expr.size() - 2u));
                    }
                    if (beh_expr.empty()) {
                        return line_err(line.line_no, StatusCode::InvalidArgument, "empty behavioral inductor expression");
                    }
                    /* Rewrite LTspice/RSpice shorthand variable `x` -> `i(<elem_id>)`. */
                    std::string x_rewritten;
                    x_rewritten.reserve(beh_expr.size() + 16u);
                    for (std::size_t i = 0; i < beh_expr.size();) {
                        const unsigned char ch = static_cast<unsigned char>(beh_expr[i]);
                        if (std::isalpha(ch) || ch == '_') {
                            const std::size_t st = i;
                            while (i < beh_expr.size() &&
                                   (std::isalnum(static_cast<unsigned char>(beh_expr[i])) || beh_expr[i] == '_')) {
                                ++i;
                            }
                            const std::string id = beh_expr.substr(st, i - st);
                            const bool prev_dot = (st > 0 && (beh_expr[st - 1u] == '.' ||
                                                              std::isdigit(static_cast<unsigned char>(beh_expr[st - 1u]))));
                            const bool next_lp = (i < beh_expr.size() && beh_expr[i] == '(');
                            if (!prev_dot && !next_lp && (id == "x" || id == "X")) {
                                x_rewritten += "i(" + elem_id + ")";
                            } else {
                                x_rewritten += id;
                            }
                        } else {
                            x_rewritten.push_back(beh_expr[i++]);
                        }
                    }
                    beh_expr = state.rewrite_behavioral_expr(x_rewritten, scope_prefix, port_map, &params);
                    core::BehavioralSourceSpec bspec{};
                    bspec.id = elem_id;
                    bspec.p = state.resolve_node(tokens[1], scope_prefix, port_map);
                    bspec.n = state.resolve_node(tokens[2], scope_prefix, port_map);
                    bspec.is_voltage = false;
                    bspec.expression = std::move(beh_expr);
                    bspec.is_flux = is_flux_expr;
                    bspec.is_inductance = is_ind_expr;
                    state.circuit.elements.push_back(std::move(bspec));
                    return Diagnostic::success();
                }
            }
            const auto core_at_3 = state.models.find(to_lower(tokens[3]));
            const bool is_core_3 = (core_at_3 != state.models.end() && core_at_3->second.kind == ModelDef::Kind::Core);
            const auto core_at_4 = (tokens.size() >= 5u) ? state.models.find(to_lower(tokens[4])) : state.models.end();
            const bool is_core_4 = (!is_core_3 && tokens.size() >= 5u && core_at_4 != state.models.end() &&
                                    core_at_4->second.kind == ModelDef::Kind::Core);
            if (is_core_3 || is_core_4) {
                core::SaturableCoreSpec spec = is_core_3 ? core_at_3->second.core_template
                                                         : core_at_4->second.core_template;
                spec.id = elem_id;
                spec.p = state.resolve_node(tokens[1], scope_prefix, port_map);
                spec.n = state.resolve_node(tokens[2], scope_prefix, port_map);
                std::size_t opt_start = is_core_3 ? 4u : 5u;
                if (is_core_4) {
                    if (auto d = eval_value(line.line_no, tokens[3], params, spec.turns); !d.ok()) return d;
                }
                for (std::size_t i = opt_start; i < tokens.size(); ++i) {
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) {
                        if (is_core_3 && i == opt_start) {
                            if (auto d = eval_value(line.line_no, tokens[i], params, spec.turns); !d.ok()) return d;
                            continue;
                        }
                        return line_err(line.line_no, StatusCode::InvalidArgument,
                                        "unexpected saturable core option '" + tokens[i] + "'");
                    }
                    const std::string k = to_lower(tokens[i].substr(0, eq));
                    double v = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                    if (k == "n" || k == "turns") spec.turns = v;
                    else if (k == "area") spec.area_m2 = v;
                    else if (k == "path" || k == "len" || k == "lm") spec.path_m = v;
                    else if (k == "gap") spec.gap_m = v;
                    else if (k == "rw" || k == "rs") spec.r_winding_ohms = v;
                    else if (k == "lleak") spec.l_leak_henries = v;
                    else if (k == "ic") spec.ic_amps = v;
                    else {
                        return line_err(line.line_no, StatusCode::InvalidArgument,
                                        "unsupported saturable core instance parameter '" + k + "'");
                    }
                }
                state.circuit.elements.push_back(std::move(spec));
                return Diagnostic::success();
            }
            PassiveModelParams mp{};
            std::size_t opt_idx = 4u;
            double h = 0.0;
            const auto mit3 = state.models.find(to_lower(tokens[3]));
            if (mit3 != state.models.end() && mit3->second.kind == ModelDef::Kind::Inductor) {
                mp = mit3->second.passive_params;
                if (auto d = req_tokens(5u, "Inductor"); !d.ok()) return d;
                if (auto d = eval_value(line.line_no, tokens[4], params, h); !d.ok()) return d;
                opt_idx = 5u;
            } else {
                if (auto d = eval_value(line.line_no, tokens[3], params, h); !d.ok()) return d;
                if (opt_idx < tokens.size()) {
                    const auto mit4 = state.models.find(to_lower(tokens[opt_idx]));
                    if (mit4 != state.models.end() && mit4->second.kind == ModelDef::Kind::Inductor) {
                        mp = mit4->second.passive_params;
                        ++opt_idx;
                    }
                }
            }
            std::optional<double> ic;
            double tc1 = mp.tc1, tc2 = mp.tc2, tnom_c = mp.tnom_c;
            double temp_c = state.options.temperature_c;
            double mult = 1.0, scale = 1.0;
            double rser = 0.0, rpar = 0.0, cpar = 0.0;
            for (std::size_t i = opt_idx; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "unexpected inductor option '" + tokens[i] + "'");
                }
                const std::string k = to_lower(tokens[i].substr(0, eq));
                double v = 0.0;
                if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                if (k == "ic") ic = v;
                else if (k == "tc1" || k == "tc") {
                    tc1 = v;
                    if (k == "tc" && tokens[i].find(',') == std::string::npos && i + 1u < tokens.size() &&
                        tokens[i + 1u].find('=') == std::string::npos) {
                        double tc2_v = 0.0;
                        if (eval_value(line.line_no, tokens[i + 1u], params, tc2_v).ok()) {
                            tc2 = tc2_v;
                            ++i;
                        }
                    }
                } else if (k == "tc2") tc2 = v;
                else if (k == "tnom") tnom_c = v;
                else if (k == "temp" || k == "dtemp") temp_c = (k == "dtemp") ? (state.options.temperature_c + v) : v;
                else if (k == "m" || k == "mult") mult *= v;
                else if (k == "scale") scale = v;
                else if (k == "rser" || k == "rs") rser = v;
                else if (k == "rpar") rpar = v;
                else if (k == "cpar") cpar = v;
                else if (k == "ipk" || k == "irms") {
                    /* Accepted LTspice/RSpice rating metadata. */
                } else {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "unexpected inductor option '" + tokens[i] + "'");
                }
            }
            if (mult <= 0.0 || scale <= 0.0 || rser < 0.0 || rpar < 0.0 || cpar < 0.0) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "invalid inductor multiplier, scale, or parasitic value");
            }
            const double dt = temp_c - tnom_c;
            const double eff_h = (h * scale * (1.0 + tc1 * dt + tc2 * dt * dt)) / mult;
            const NodeId l_np = state.resolve_node(tokens[1], scope_prefix, port_map);
            const NodeId l_nn = state.resolve_node(tokens[2], scope_prefix, port_map);
            if (rpar > 0.0) {
                state.circuit.elements.push_back(core::ResistorSpec{elem_id + "__rpar", l_np, l_nn, rpar / mult});
            }
            if (cpar > 0.0) {
                state.circuit.elements.push_back(core::CapacitorSpec{elem_id + "__cpar", l_np, l_nn, cpar * mult, std::nullopt});
            }
            NodeId ind_p = l_np;
            if (rser > 0.0) {
                const NodeId n_rs = state.circuit.get_or_add_node(to_lower(elem_id) + "__rser");
                state.circuit.elements.push_back(core::ResistorSpec{elem_id + "__rser", l_np, n_rs, rser / mult});
                ind_p = n_rs;
            }
            state.circuit.elements.push_back(core::InductorSpec{elem_id, ind_p, l_nn, eff_h, ic});
            return Diagnostic::success();
        }
        case 'K': {
            if (auto d = req_tokens(4u, "Mutual inductance"); !d.ok()) return d;
            /* Support standard `K1 L1 L2 [L3 ...] k` and Xyce/PSpice nonlinear core `K1 L1 L2 [L3 ...] k <core_model>`. */
            std::size_t k_idx = tokens.size() - 1u;
            bool has_core_model = false;
            double core_rw_default = 0.0;
            if (tokens.size() >= 4u) {
                const auto cmit = state.models.find(to_lower(tokens.back()));
                if (cmit != state.models.end() && cmit->second.kind == ModelDef::Kind::Core) {
                    has_core_model = true;
                    core_rw_default = (cmit->second.core_template.r_winding_ohms > 0.0)
                                          ? cmit->second.core_template.r_winding_ohms
                                          : 1.0e-4;
                    k_idx = tokens.size() - 2u;
                }
            }
            double k = 0.0;
            if (auto d = eval_value(line.line_no, tokens[k_idx], params, k); !d.ok()) return d;
            if (has_core_model && std::abs(k) >= 1.0) {
                /* Nonlinear magnetic core decks in Xyce commonly specify unity coupling k=1.0; clamp strictly inside (-1, 1) for nonsingular MNA. */
                k = std::copysign(0.9999, k);
            }
            const std::size_t n_ind = k_idx - 1u; /* tokens[1 .. k_idx-1] */
            if (has_core_model && n_ind == 1u) {
                /* Single-winding nonlinear magnetic core: replace L1 with native Jiles-Atherton SaturableCoreSpec. */
                const auto cmit = state.models.find(to_lower(tokens.back()));
                const std::string want_low = to_lower(ElaboratorState::scoped_id(tokens[1], scope_prefix));
                for (std::size_t ei = 0u; ei < state.circuit.elements.size(); ++ei) {
                    if (const auto* lsp = std::get_if<core::InductorSpec>(&state.circuit.elements[ei])) {
                        if (to_lower(lsp->id) == want_low) {
                            core::SaturableCoreSpec sc = cmit->second.core_template;
                            sc.id = lsp->id;
                            sc.p = lsp->p;
                            sc.n = lsp->n;
                            sc.ic_amps = lsp->ic_amps;
                            sc.turns = std::max(1.0, lsp->henries);
                            if (sc.r_winding_ohms <= 0.0) sc.r_winding_ohms = core_rw_default;
                            state.circuit.elements[ei] = std::move(sc);
                            return Diagnostic::success();
                        }
                    }
                }
                return line_err(line.line_no, StatusCode::InvalidArgument,
                                "single-winding core '" + raw_name + "' references unknown inductor '" + tokens[1] + "'");
            }
            if (has_core_model) {
                for (std::size_t a = 0u; a < n_ind; ++a) {
                    const std::string want_low = to_lower(ElaboratorState::scoped_id(tokens[1u + a], scope_prefix));
                    std::size_t ind_idx = state.circuit.elements.size();
                    std::string ind_id;
                    for (std::size_t ei = 0u; ei < state.circuit.elements.size(); ++ei) {
                        if (const auto* lsp = std::get_if<core::InductorSpec>(&state.circuit.elements[ei])) {
                            if (to_lower(lsp->id) == want_low) {
                                ind_idx = ei;
                                ind_id = lsp->id;
                                break;
                            }
                        }
                    }
                    if (ind_idx < state.circuit.elements.size()) {
                        const std::string rser_low = to_lower(ind_id + "__rser");
                        const std::string crw_low = to_lower(ind_id + "__core_rw");
                        bool has_rw = false;
                        for (const auto& el : state.circuit.elements) {
                            const std::string eid_low = to_lower(core::element_id(el));
                            if (eid_low == rser_low || eid_low == crw_low) {
                                has_rw = true;
                                break;
                            }
                        }
                        if (!has_rw) {
                            const NodeId n_rw = state.circuit.get_or_add_node(crw_low);
                            auto& lsp = std::get<core::InductorSpec>(state.circuit.elements[ind_idx]);
                            const NodeId orig_p = lsp.p;
                            lsp.p = n_rw;
                            state.circuit.elements.push_back(core::ResistorSpec{ind_id + "__core_rw", orig_p, n_rw, core_rw_default});
                        }
                    }
                }
            }
            if (n_ind == 2u) {
                state.circuit.elements.push_back(core::MutualInductanceSpec{
                    elem_id,
                    ElaboratorState::scoped_id(tokens[1], scope_prefix),
                    ElaboratorState::scoped_id(tokens[2], scope_prefix),
                    k});
            } else {
                for (std::size_t a = 0; a < n_ind; ++a) {
                    for (std::size_t b = a + 1u; b < n_ind; ++b) {
                        state.circuit.elements.push_back(core::MutualInductanceSpec{
                            elem_id + "__" + std::to_string(a) + "_" + std::to_string(b),
                            ElaboratorState::scoped_id(tokens[1u + a], scope_prefix),
                            ElaboratorState::scoped_id(tokens[1u + b], scope_prefix),
                            k});
                    }
                }
            }
            return Diagnostic::success();
        }
        case 'V': {
            if (auto d = req_tokens(3u, "Voltage source"); !d.ok()) return d;
            double dc = 0.0;
            std::complex<double> ac{0.0, 0.0};
            std::optional<core::Waveform> wf;
            SourceParasitics sp{};
            if (auto d = parse_independent_source_tail(
                    line.line_no, tokens, 3u, params, state.parse_opts.base_dir, dc, ac, wf, &sp);
                !d.ok()) {
                return d;
            }
            const NodeId np = state.resolve_node(tokens[1], scope_prefix, port_map);
            const NodeId nn = state.resolve_node(tokens[2], scope_prefix, port_map);
            NodeId src_p = np;
            if (sp.rser_ohms > 0.0) {
                const NodeId vint = state.circuit.get_or_add_node(to_lower(elem_id) + "__rser");
                state.circuit.elements.push_back(core::ResistorSpec{elem_id + "__rser", np, vint, sp.rser_ohms});
                src_p = vint;
            }
            if (sp.rpar_ohms > 0.0) {
                state.circuit.elements.push_back(core::ResistorSpec{elem_id + "__rpar", np, nn, sp.rpar_ohms});
            }
            if (sp.cpar_farads > 0.0) {
                state.circuit.elements.push_back(core::CapacitorSpec{elem_id + "__cpar", np, nn, sp.cpar_farads, std::nullopt});
            }
            if (sp.port_num > 0) {
                /* ngspice RF port syntax: VPORT1 in 0 0 portnum=1 z0=50 */
                const std::size_t idx = static_cast<std::size_t>(sp.port_num - 1);
                if (state.declared_ports.size() <= idx) {
                    state.declared_ports.resize(idx + 1u);
                }
                state.declared_ports[idx] = SpPortDecl{np, nn, sp.port_z0_ohms};
                if (sp.rser_ohms <= 0.0) {
                    const NodeId vint = state.circuit.get_or_add_node(to_lower(elem_id) + "__z0");
                    state.circuit.elements.push_back(core::ResistorSpec{elem_id + "__z0", np, vint, sp.port_z0_ohms});
                    src_p = vint;
                }
            }
            state.circuit.elements.push_back(core::VoltageSourceSpec{
                elem_id,
                src_p,
                nn,
                dc,
                ac,
                std::move(wf),
                sp.m_mult,
                std::move(sp.extra_tones)});
            return Diagnostic::success();
        }
        case 'I': {
            if (auto d = req_tokens(3u, "Current source"); !d.ok()) return d;
            double dc = 0.0;
            std::complex<double> ac{0.0, 0.0};
            std::optional<core::Waveform> wf;
            SourceParasitics sp{};
            if (auto d = parse_independent_source_tail(
                    line.line_no, tokens, 3u, params, state.parse_opts.base_dir, dc, ac, wf, &sp);
                !d.ok()) {
                return d;
            }
            const NodeId np = state.resolve_node(tokens[1], scope_prefix, port_map);
            const NodeId nn = state.resolve_node(tokens[2], scope_prefix, port_map);
            if (sp.rpar_ohms > 0.0) {
                state.circuit.elements.push_back(core::ResistorSpec{elem_id + "__rpar", np, nn, sp.rpar_ohms});
            }
            if (sp.cpar_farads > 0.0) {
                state.circuit.elements.push_back(core::CapacitorSpec{elem_id + "__cpar", np, nn, sp.cpar_farads, std::nullopt});
            }
            state.circuit.elements.push_back(core::CurrentSourceSpec{
                elem_id,
                np,
                nn,
                dc,
                ac,
                std::move(wf),
                sp.m_mult,
                std::move(sp.extra_tones)});
            return Diagnostic::success();
        }
        case 'G': {
            bool handled = false;
            if (auto d = try_elaborate_behavioral_controlled_source(
                    'G', elem_id, line.line_no, tokens, scope_prefix, port_map, params, state, handled);
                !d.ok() || handled) {
                return d;
            }
            if (auto d = req_tokens(6u, "VCCS"); !d.ok()) return d;
            double gm = 0.0;
            if (auto d = eval_value(line.line_no, tokens[5], params, gm); !d.ok()) return d;
            state.circuit.elements.push_back(core::VccsSpec{
                elem_id,
                state.resolve_node(tokens[1], scope_prefix, port_map),
                state.resolve_node(tokens[2], scope_prefix, port_map),
                state.resolve_node(tokens[3], scope_prefix, port_map),
                state.resolve_node(tokens[4], scope_prefix, port_map),
                gm});
            return Diagnostic::success();
        }
        case 'E': {
            bool handled = false;
            if (auto d = try_elaborate_behavioral_controlled_source(
                    'E', elem_id, line.line_no, tokens, scope_prefix, port_map, params, state, handled);
                !d.ok() || handled) {
                return d;
            }
            if (auto d = req_tokens(6u, "VCVS"); !d.ok()) return d;
            double gain = 0.0;
            if (auto d = eval_value(line.line_no, tokens[5], params, gain); !d.ok()) return d;
            state.circuit.elements.push_back(core::VcvsSpec{
                elem_id,
                state.resolve_node(tokens[1], scope_prefix, port_map),
                state.resolve_node(tokens[2], scope_prefix, port_map),
                state.resolve_node(tokens[3], scope_prefix, port_map),
                state.resolve_node(tokens[4], scope_prefix, port_map),
                gain});
            return Diagnostic::success();
        }
        case 'F': {
            bool handled = false;
            if (auto d = try_elaborate_behavioral_controlled_source(
                    'F', elem_id, line.line_no, tokens, scope_prefix, port_map, params, state, handled);
                !d.ok() || handled) {
                return d;
            }
            if (auto d = req_tokens(5u, "CCCS"); !d.ok()) return d;
            double gain = 0.0;
            if (auto d = eval_value(line.line_no, tokens[4], params, gain); !d.ok()) return d;
            state.circuit.elements.push_back(core::CccsSpec{
                elem_id,
                state.resolve_node(tokens[1], scope_prefix, port_map),
                state.resolve_node(tokens[2], scope_prefix, port_map),
                ElaboratorState::scoped_id(tokens[3], scope_prefix),
                gain});
            return Diagnostic::success();
        }
        case 'H': {
            bool handled = false;
            if (auto d = try_elaborate_behavioral_controlled_source(
                    'H', elem_id, line.line_no, tokens, scope_prefix, port_map, params, state, handled);
                !d.ok() || handled) {
                return d;
            }
            if (auto d = req_tokens(5u, "CCVS"); !d.ok()) return d;
            double rm = 0.0;
            if (auto d = eval_value(line.line_no, tokens[4], params, rm); !d.ok()) return d;
            state.circuit.elements.push_back(core::CcvsSpec{
                elem_id,
                state.resolve_node(tokens[1], scope_prefix, port_map),
                state.resolve_node(tokens[2], scope_prefix, port_map),
                ElaboratorState::scoped_id(tokens[3], scope_prefix),
                rm});
            return Diagnostic::success();
        }
        case 'D': {
            if (auto d = req_tokens(4u, "Diode"); !d.ok()) return d;
            const std::string mname = to_lower(tokens[3]);
            const auto mit = state.models.find(mname);
            if (mit == state.models.end()) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "unresolved diode .MODEL '" + tokens[3] + "'");
            }
            const auto np = state.resolve_node(tokens[1], scope_prefix, port_map);
            const auto nn = state.resolve_node(tokens[2], scope_prefix, port_map);
            if (mit->second.kind == ModelDef::Kind::Osdi) {
                core::OsdiInstanceSpec inst{};
                inst.id = elem_id;
                inst.library_path = mit->second.osdi_library_path;
                inst.model_name = mit->second.osdi_model_name;
                inst.model_params = mit->second.osdi_model_params;
                inst.candidate_library_paths = mit->second.osdi_candidate_libs;
                inst.terminals = {np, nn};
                for (std::size_t i = 4u; i < tokens.size(); ++i) {
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) {
                        const std::string low = to_lower(tokens[i]);
                        if (low == "off" || low == "on") continue;
                        double area_v = 1.0;
                        if (auto d = eval_value(line.line_no, tokens[i], params, area_v); !d.ok()) return d;
                        inst.instance_params.emplace_back("area", area_v);
                    } else {
                        double v = 0.0;
                        if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                        inst.instance_params.emplace_back(to_lower(tokens[i].substr(0, eq)), v);
                    }
                }
                state.circuit.elements.push_back(std::move(inst));
                return Diagnostic::success();
            }
            if (mit->second.kind != ModelDef::Kind::Diode) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "model '" + tokens[3] + "' is not a diode/OSDI model");
            }
            core::DiodeSpec spec = mit->second.diode_template;
            spec.id = elem_id;
            spec.p = np;
            spec.n = nn;
            for (std::size_t i = 4u; i < tokens.size(); ++i) {
                const std::string low = to_lower(tokens[i]);
                if (low == "off" || low == "on") continue;
                if (low == "noiseless") {
                    spec.noiseless = true;
                    continue;
                }
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    if (auto d = eval_value(line.line_no, tokens[i], params, spec.area); !d.ok()) return d;
                } else {
                    const std::string k = to_lower(tokens[i].substr(0, eq));
                    double v = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                    if (k == "area" || k == "ab") spec.area = v;
                    else if (k == "m" || k == "mult" || k == "mfactor") spec.m_mult *= v;
                    else if (k == "temp") spec.instance_temp_c = v;
                    else if (k == "noiseless") spec.noiseless = (v != 0.0);
                    else if (k == "dtemp" || k == "ic" || k == "pj" || k == "l" || k == "w" || k == "ls" || k == "lg") {
                        /* Accepted canonical SPICE3f5/ngspice/JUNCAP diode instance option. */
                    } else {
                        return line_err(line.line_no, StatusCode::InvalidArgument,
                                        "unsupported diode instance parameter '" + k + "'");
                    }
                }
            }
            /* Shorted 2-terminal diode (p == n, e.g. grounded subcircuit clamp diode): identically 0 A / 0 C. */
            if (np.value == nn.value) {
                return Diagnostic::success();
            }
            state.circuit.elements.push_back(std::move(spec));
            return Diagnostic::success();
        }
        case 'B': {
            if (auto d = req_tokens(4u, "Behavioral source"); !d.ok()) return d;
            /* Peel off optional trailing temperature/multiplier clauses (e.g. B2 2 0 i=v(1) tc1=0.001). */
            auto is_b_opt = [](const std::string& tok) -> bool {
                const std::size_t eq = tok.find('=');
                if (eq == std::string::npos) return false;
                const std::string k = to_lower(tok.substr(0, eq));
                return k == "tc" || k == "tc1" || k == "tc2" || k == "tnom" || k == "tref" ||
                       k == "temp" || k == "dtemp" || k == "m" || k == "mult" || k == "mfactor" ||
                       k == "reciproctc" || k == "reciprocm";
            };
            std::size_t b_opt_start = tokens.size();
            while (b_opt_start > 4u && is_b_opt(tokens[b_opt_start - 1u])) {
                --b_opt_start;
            }
            double b_tc1 = 0.0, b_tc2 = 0.0, b_tnom = state.options.tnom_c;
            double b_temp = state.options.temperature_c, b_mult = 1.0;
            bool recip_tc = false, recip_m = false;
            for (std::size_t oi = b_opt_start; oi < tokens.size(); ++oi) {
                const std::size_t oeq = tokens[oi].find('=');
                const std::string ok = to_lower(tokens[oi].substr(0, oeq));
                const std::string ovs = tokens[oi].substr(oeq + 1u);
                if (ok == "tc") {
                    const std::size_t comma = ovs.find(',');
                    if (comma == std::string::npos) {
                        if (auto d = eval_value(line.line_no, ovs, params, b_tc1); !d.ok()) return d;
                    } else {
                        if (auto d = eval_value(line.line_no, ovs.substr(0, comma), params, b_tc1); !d.ok()) return d;
                        if (auto d = eval_value(line.line_no, ovs.substr(comma + 1u), params, b_tc2); !d.ok()) return d;
                    }
                    continue;
                }
                double ov = 0.0;
                if (auto d = eval_value(line.line_no, ovs, params, ov); !d.ok()) return d;
                if (ok == "tc1") b_tc1 = ov;
                else if (ok == "tc2") b_tc2 = ov;
                else if (ok == "tnom" || ok == "tref") b_tnom = ov;
                else if (ok == "temp") b_temp = ov;
                else if (ok == "dtemp") b_temp = state.options.temperature_c + ov;
                else if (ok == "m" || ok == "mult" || ok == "mfactor") b_mult *= ov;
                else if (ok == "reciproctc") recip_tc = (ov != 0.0);
                else if (ok == "reciprocm") recip_m = (ov != 0.0);
            }
            const double b_dt = b_temp - b_tnom;
            const double tc_fac = 1.0 + b_tc1 * b_dt + b_tc2 * b_dt * b_dt;
            const double scale_fac = (recip_tc ? (1.0 / tc_fac) : tc_fac) * (recip_m ? (1.0 / b_mult) : b_mult);

            /* Reconstruct everything between node tokens and trailing options verbatim. */
            std::string expr_tail;
            for (std::size_t i = 3u; i < b_opt_start; ++i) {
                if (i > 3u) expr_tail.push_back(' ');
                expr_tail += tokens[i];
            }
            const std::string low = to_lower(trim(expr_tail));
            const std::string raw = trim(expr_tail);
            bool is_voltage = false;
            std::string rhs_expr;
            if (!low.empty() && (low[0] == 'v' || low[0] == 'i')) {
                std::size_t eq_p = 1u;
                while (eq_p < low.size() && std::isspace(static_cast<unsigned char>(low[eq_p]))) ++eq_p;
                if (eq_p < low.size() && low[eq_p] == '=') {
                    is_voltage = (low[0] == 'v');
                    rhs_expr = raw.substr(eq_p + 1u);
                } else {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "B-source requires V=<expr> or I=<expr>");
                }
            } else {
                return line_err(line.line_no, StatusCode::InvalidArgument, "B-source requires V=<expr> or I=<expr>");
            }
            rhs_expr = trim(rhs_expr);
            while (rhs_expr.size() >= 2u &&
                   ((rhs_expr.front() == '{' && rhs_expr.back() == '}') ||
                    (rhs_expr.front() == '\'' && rhs_expr.back() == '\''))) {
                rhs_expr = trim(rhs_expr.substr(1u, rhs_expr.size() - 2u));
            }
            const std::string rhs_low = to_lower(rhs_expr);
            bool expanded_poly = false;
            if (rhs_low.rfind("poly(", 0) == 0 || rhs_low.rfind("poly ", 0) == 0 || rhs_low.rfind("poly\t", 0) == 0) {
                std::size_t pos = 4u;
                while (pos < rhs_expr.size() && std::isspace(static_cast<unsigned char>(rhs_expr[pos]))) ++pos;
                std::size_t dim = 1u;
                if (pos < rhs_expr.size() && rhs_expr[pos] == '(') {
                    const std::size_t rp = rhs_expr.find(')', pos + 1u);
                    if (rp == std::string::npos) {
                        return line_err(line.line_no, StatusCode::InvalidArgument, "unterminated POLY(n) in B-source");
                    }
                    double dv = 0.0;
                    if (auto d = eval_value(line.line_no, rhs_expr.substr(pos + 1u, rp - pos - 1u), params, dv); !d.ok()) return d;
                    if (dv < 1.0 || dv > 16.0) {
                        return line_err(line.line_no, StatusCode::InvalidArgument, "B-source POLY dimension out of range [1,16]");
                    }
                    dim = static_cast<std::size_t>(std::llround(dv));
                    pos = rp + 1u;
                }
                std::vector<std::string> ctrl_vars;
                ctrl_vars.reserve(dim);
                for (std::size_t vi = 0u; vi < dim; ++vi) {
                    while (pos < rhs_expr.size() && (std::isspace(static_cast<unsigned char>(rhs_expr[pos])) || rhs_expr[pos] == ',')) ++pos;
                    if (pos >= rhs_expr.size()) {
                        return line_err(line.line_no, StatusCode::InvalidArgument, "B-source POLY missing control variable");
                    }
                    const std::size_t vstart = pos;
                    int pdepth = 0;
                    while (pos < rhs_expr.size()) {
                        const char ch = rhs_expr[pos];
                        if (ch == '(') ++pdepth;
                        else if (ch == ')') {
                            if (pdepth > 0) --pdepth;
                        } else if (pdepth == 0 && (std::isspace(static_cast<unsigned char>(ch)) || ch == ',')) {
                            break;
                        }
                        ++pos;
                    }
                    ctrl_vars.push_back(state.rewrite_behavioral_expr(
                        trim(rhs_expr.substr(vstart, pos - vstart)), scope_prefix, port_map, &params));
                }
                const auto ctoks = tokenize_spice_line(rhs_expr.substr(pos));
                std::vector<double> coeffs;
                coeffs.reserve(ctoks.size());
                for (const auto& ct : ctoks) {
                    double cv = 0.0;
                    if (auto d = eval_value(line.line_no, ct, params, cv); !d.ok()) return d;
                    coeffs.push_back(cv);
                }
                rhs_expr = build_poly_expr(ctrl_vars, coeffs);
                expanded_poly = true;
            }
            if (!expanded_poly) {
                rhs_expr = state.rewrite_behavioral_expr(rhs_expr, scope_prefix, port_map, &params);
            }
            if (std::abs(scale_fac - 1.0) > 1.0e-15) {
                std::ostringstream oss;
                oss << std::setprecision(17) << scale_fac;
                rhs_expr = "(" + rhs_expr + ")*(" + oss.str() + ")";
            }

            /* Helper: check if entire expression is a single top-level call `fn(inner)` and extract `inner`. */
            auto match_top_call = [](const std::string& expr, const std::string& fn_low, std::string& out_inner) -> bool {
                const std::string tr = trim(expr);
                const std::string tl = to_lower(tr);
                if (tl.size() <= fn_low.size() + 2u || tl.rfind(fn_low, 0) != 0) return false;
                std::size_t p = fn_low.size();
                while (p < tr.size() && std::isspace(static_cast<unsigned char>(tr[p]))) ++p;
                if (p >= tr.size() || tr[p] != '(' || tr.back() != ')') return false;
                int depth = 0;
                for (std::size_t i = p; i < tr.size(); ++i) {
                    if (tr[i] == '(') ++depth;
                    else if (tr[i] == ')') {
                        --depth;
                        if (depth == 0 && i + 1u < tr.size()) return false;
                    }
                }
                if (depth != 0) return false;
                out_inner = trim(tr.substr(p + 1u, tr.size() - p - 2u));
                return !out_inner.empty();
            };

            /* Lower all nested idt(x [, ic]) / sdt(x [, ic]) and ddt(x) calls into exact MNA state nodes. */
            std::size_t op_counter = 0u;
            auto lower_time_ops = [&](auto&& self, const std::string& expr_in, std::string& expr_out, int depth) -> Diagnostic {
                if (depth > 8) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "excessive nesting of ddt/idt operators");
                }
                expr_out.clear();
                expr_out.reserve(expr_in.size() + 16u);
                std::size_t i = 0;
                const std::size_t n = expr_in.size();
                while (i < n) {
                    const bool prev_id =
                        (i > 0u) && (std::isalnum(static_cast<unsigned char>(expr_in[i - 1u])) ||
                                     expr_in[i - 1u] == '_' || expr_in[i - 1u] == '.');
                    if (!prev_id && (std::isalpha(static_cast<unsigned char>(expr_in[i])) || expr_in[i] == '_')) {
                        std::size_t j = i + 1u;
                        while (j < n && (std::isalnum(static_cast<unsigned char>(expr_in[j])) || expr_in[j] == '_')) ++j;
                        std::size_t k = j;
                        while (k < n && std::isspace(static_cast<unsigned char>(expr_in[k]))) ++k;
                        const std::string ident = expr_in.substr(i, j - i);
                        const std::string ilow = to_lower(ident);
                        if (k < n && expr_in[k] == '(' && (ilow == "idt" || ilow == "sdt" || ilow == "ddt")) {
                            int pdepth = 0;
                            std::vector<std::string> args_v;
                            std::size_t astart = k + 1u;
                            std::size_t close = std::string::npos;
                            for (std::size_t p = k; p < n; ++p) {
                                if (expr_in[p] == '(') ++pdepth;
                                else if (expr_in[p] == ')') {
                                    --pdepth;
                                    if (pdepth == 0) {
                                        args_v.push_back(trim(expr_in.substr(astart, p - astart)));
                                        close = p;
                                        break;
                                    }
                                } else if (expr_in[p] == ',' && pdepth == 1) {
                                    args_v.push_back(trim(expr_in.substr(astart, p - astart)));
                                    astart = p + 1u;
                                }
                            }
                            if (close == std::string::npos || args_v.empty() || args_v[0].empty()) {
                                return line_err(line.line_no, StatusCode::InvalidArgument, "malformed " + ident + "(...) call");
                            }
                            std::string lowered_arg;
                            if (auto d = self(self, args_v[0], lowered_arg, depth + 1); !d.ok()) return d;
                            const std::string tag = std::to_string(++op_counter);
                            if (ilow == "ddt") {
                                const std::string node_name = "__ddt_" + to_lower(elem_id) + "_" + tag;
                                const NodeId n_ddt = state.circuit.get_or_add_node(node_name);
                                core::BehavioralSourceSpec b_ddt{};
                                b_ddt.id = elem_id + "__ddt_" + tag;
                                b_ddt.p = n_ddt;
                                b_ddt.n = NodeId{0};
                                b_ddt.is_voltage = true;
                                b_ddt.expression = std::move(lowered_arg);
                                b_ddt.is_ddt = true;
                                state.circuit.elements.push_back(std::move(b_ddt));
                                expr_out += "v(" + node_name + ")";
                            } else {
                                std::optional<double> ic_val;
                                if (args_v.size() >= 2u && !args_v[1].empty()) {
                                    double icv = 0.0;
                                    if (auto d = eval_value(line.line_no, args_v[1], params, icv); !d.ok()) return d;
                                    ic_val = icv;
                                }
                                const std::string node_name = "__idt_" + to_lower(elem_id) + "_" + tag;
                                const NodeId n_idt = state.circuit.get_or_add_node(node_name);
                                /* Unit integrator: C=1F (with optional IC), R=1e12 DC path, B_i = -(arg). */
                                state.circuit.elements.push_back(core::CapacitorSpec{
                                    elem_id + "__idt_c_" + tag, n_idt, NodeId{0}, 1.0, ic_val});
                                state.circuit.elements.push_back(core::ResistorSpec{
                                    elem_id + "__idt_r_" + tag, n_idt, NodeId{0}, 1.0e12, true});
                                core::BehavioralSourceSpec b_idt{};
                                b_idt.id = elem_id + "__idt_i_" + tag;
                                b_idt.p = NodeId{0};
                                b_idt.n = n_idt;
                                b_idt.is_voltage = false;
                                b_idt.expression = std::move(lowered_arg);
                                state.circuit.elements.push_back(std::move(b_idt));
                                expr_out += "v(" + node_name + ")";
                            }
                            i = close + 1u;
                            continue;
                        }
                        expr_out += ident;
                        i = j;
                        continue;
                    }
                    expr_out.push_back(expr_in[i++]);
                }
                return Diagnostic::success();
            };

            /* Direct top-level V=ddt(inner) / I=ddt(inner) needs no extra node. */
            std::string top_ddt_inner;
            if (match_top_call(rhs_expr, "ddt", top_ddt_inner)) {
                std::string lowered_inner;
                if (auto d = lower_time_ops(lower_time_ops, top_ddt_inner, lowered_inner, 0); !d.ok()) return d;
                core::BehavioralSourceSpec bspec{};
                bspec.id = elem_id;
                bspec.p = state.resolve_node(tokens[1], scope_prefix, port_map);
                bspec.n = state.resolve_node(tokens[2], scope_prefix, port_map);
                bspec.is_voltage = is_voltage;
                bspec.expression = std::move(lowered_inner);
                bspec.is_ddt = true;
                state.circuit.elements.push_back(std::move(bspec));
                return Diagnostic::success();
            }

            std::string lowered_rhs;
            if (auto d = lower_time_ops(lower_time_ops, rhs_expr, lowered_rhs, 0); !d.ok()) return d;
            state.circuit.elements.push_back(core::BehavioralSourceSpec{
                elem_id,
                state.resolve_node(tokens[1], scope_prefix, port_map),
                state.resolve_node(tokens[2], scope_prefix, port_map),
                is_voltage,
                std::move(lowered_rhs)});
            return Diagnostic::success();
        }
        case 'S': {
            if (auto d = req_tokens(4u, "Voltage-controlled switch"); !d.ok()) return d;
            /* Support both classic 4-node form:
             *   S1 p n cp cn model [ON|OFF|IC=ON|IC=OFF]
             * and generic expression-controlled form:
             *   S1 p n model CONTROL={expr} [ON|OFF|IC=ON|IC=OFF] */
            const auto m3 = state.models.find(to_lower(tokens[3]));
            const bool is_generic_ctrl = (m3 != state.models.end() && m3->second.kind == ModelDef::Kind::Switch);
            if (!is_generic_ctrl) {
                if (auto d = req_tokens(6u, "Voltage-controlled switch"); !d.ok()) return d;
            }
            const std::size_t model_idx = is_generic_ctrl ? 3u : 5u;
            const std::string mname = to_lower(tokens[model_idx]);
            const auto mit = state.models.find(mname);
            if (mit == state.models.end() || mit->second.kind != ModelDef::Kind::Switch) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "unresolved switch .MODEL '" + tokens[model_idx] + "'");
            }
            core::SwitchSpec spec = mit->second.switch_template;
            spec.id = elem_id;
            spec.p = state.resolve_node(tokens[1], scope_prefix, port_map);
            spec.n = state.resolve_node(tokens[2], scope_prefix, port_map);
            if (!is_generic_ctrl) {
                spec.cp = state.resolve_node(tokens[3], scope_prefix, port_map);
                spec.cn = state.resolve_node(tokens[4], scope_prefix, port_map);
            }
            std::string ctrl_expr;
            for (std::size_t i = model_idx + 1u; i < tokens.size(); ++i) {
                const std::string low = to_lower(tokens[i]);
                if (low == "on" || low == "ic=on") spec.initial_on = true;
                else if (low == "off" || low == "ic=off") spec.initial_on = false;
                else if (low.rfind("control=", 0) == 0) {
                    ctrl_expr = strip_braces(unquote(tokens[i].substr(8u)));
                } else {
                    return line_err(line.line_no, StatusCode::InvalidArgument,
                                    "unsupported switch instance option '" + tokens[i] + "'");
                }
            }
            if (is_generic_ctrl) {
                if (ctrl_expr.empty()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument,
                                    "generic switch requires CONTROL={expr}");
                }
                spec.control_expression = ctrl_expr;
                const NodeId ctrl_nd = state.circuit.get_or_add_node(to_lower(elem_id) + "__ctrl");
                state.circuit.elements.push_back(core::BehavioralSourceSpec{
                    elem_id + "__ctrlb",
                    ctrl_nd,
                    NodeId{0},
                    true,
                    to_lower(ctrl_expr)});
                spec.cp = ctrl_nd;
                spec.cn = NodeId{0};
            }
            state.circuit.elements.push_back(std::move(spec));
            return Diagnostic::success();
        }
        case 'W': {
            if (auto d = req_tokens(5u, "Current-controlled switch"); !d.ok()) return d;
            const std::string mname = to_lower(tokens[4]);
            const auto mit = state.models.find(mname);
            if (mit == state.models.end() || mit->second.kind != ModelDef::Kind::CurrentSwitch) {
                return line_err(line.line_no, StatusCode::InvalidArgument,
                                "unresolved current switch .MODEL '" + tokens[4] + "'");
            }
            core::CurrentSwitchSpec spec = mit->second.cswitch_template;
            spec.id = elem_id;
            spec.p = state.resolve_node(tokens[1], scope_prefix, port_map);
            spec.n = state.resolve_node(tokens[2], scope_prefix, port_map);
            spec.control_source_id = ElaboratorState::scoped_id(tokens[3], scope_prefix);
            for (std::size_t i = 5u; i < tokens.size(); ++i) {
                const std::string low = to_lower(tokens[i]);
                if (low == "on" || low == "ic=on") spec.initial_on = true;
                else if (low == "off" || low == "ic=off") spec.initial_on = false;
                else {
                    return line_err(line.line_no, StatusCode::InvalidArgument,
                                    "unsupported current switch instance option '" + tokens[i] + "'");
                }
            }
            state.circuit.elements.push_back(std::move(spec));
            return Diagnostic::success();
        }
        case 'T': {
            if (auto d = req_tokens(6u, "Transmission line"); !d.ok()) return d;
            core::TransmissionLineSpec spec{};
            spec.id = elem_id;
            spec.p1 = state.resolve_node(tokens[1], scope_prefix, port_map);
            spec.n1 = state.resolve_node(tokens[2], scope_prefix, port_map);
            spec.p2 = state.resolve_node(tokens[3], scope_prefix, port_map);
            spec.n2 = state.resolve_node(tokens[4], scope_prefix, port_map);
            bool has_z0 = false, has_td = false;
            for (std::size_t i = 5u; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "expected Z0=... TD=... in T element");
                }
                const std::string k = to_lower(tokens[i].substr(0, eq));
                double v = 0.0;
                if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                if (k == "z0" || k == "zo") {
                    spec.z0_ohms = v;
                    has_z0 = true;
                } else if (k == "td") {
                    spec.td_s = v;
                    has_td = true;
                } else {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "unsupported T parameter '" + k + "'");
                }
            }
            if (!has_z0 || !has_td) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "T element requires both Z0 and TD");
            }
            state.circuit.elements.push_back(std::move(spec));
            return Diagnostic::success();
        }
        case 'M': {
            if (auto d = req_tokens(5u, "MOSFET/VDMOS"); !d.ok()) return d;
            /* Support 3-terminal VDMOS/IGBT: M<id> d g s <model>
             * 4-terminal MOSFET/VDMOS/OSDI: M<id> d g s b <model>
             * 5/6/7-terminal BSIM3SOI:      M<id> d g s e b [p [t]] <model> [params...] */
            const auto m3_at_4 = state.models.find(to_lower(tokens[4]));
            const bool is_3t_vdmos_or_igbt = (m3_at_4 != state.models.end() &&
                                              (m3_at_4->second.kind == ModelDef::Kind::Vdmos ||
                                               m3_at_4->second.kind == ModelDef::Kind::Igbt));
            std::size_t model_idx = 5u;
            if (is_3t_vdmos_or_igbt) {
                model_idx = 4u;
            } else {
                if (auto d = req_tokens(6u, "MOSFET"); !d.ok()) return d;
                if (state.models.find(to_lower(tokens[5])) == state.models.end()) {
                    const std::size_t max_scan = std::min<std::size_t>(tokens.size(), 9u);
                    for (std::size_t cand = 6u; cand < max_scan; ++cand) {
                        if (tokens[cand].find('=') != std::string::npos) break;
                        if (state.models.find(to_lower(tokens[cand])) != state.models.end()) {
                            model_idx = cand;
                            break;
                        }
                    }
                }
            }
            const std::string mname = to_lower(tokens[model_idx]);
            const auto nd = state.resolve_node(tokens[1], scope_prefix, port_map);
            const auto ng = state.resolve_node(tokens[2], scope_prefix, port_map);
            const auto ns = state.resolve_node(tokens[3], scope_prefix, port_map);

            /* Pre-parse geometry W/L so geometry-binned SKY130/GF180MCU models select the right bin. */
            double inst_w_m = 1.0e-6;
            double inst_l_m = 1.0e-6;
            bool w_explicit = false;
            bool l_explicit = false;
            if (!is_3t_vdmos_or_igbt) {
                for (std::size_t i = model_idx + 1u; i < tokens.size(); ++i) {
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) continue;
                    const std::string k = to_lower(tokens[i].substr(0, eq));
                    if (k == "w" || k == "l") {
                        double v = 0.0;
                        if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                        if (k == "w") { inst_w_m = v * state.options.scale; w_explicit = true; }
                        else { inst_l_m = v * state.options.scale; l_explicit = true; }
                    }
                }
            }

            const ModelDef* mdef = state.resolve_model(mname, inst_l_m, inst_w_m);
            if (mdef == nullptr) {
                return line_err(line.line_no, StatusCode::InvalidArgument,
                                "unresolved MOSFET/VDMOS .MODEL '" + tokens[model_idx] + "'");
            }

            if (mdef->kind == ModelDef::Kind::Igbt) {
                core::IgbtSpec spec = mdef->igbt_template;
                spec.id = elem_id;
                spec.c = nd;
                spec.g = ng;
                spec.e = ns;
                for (std::size_t i = model_idx + 1u; i < tokens.size(); ++i) {
                    const std::string low = to_lower(tokens[i]);
                    if (low == "off" || low == "on") continue;
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) {
                        if (auto d = eval_value(line.line_no, tokens[i], params, spec.area); !d.ok()) return d;
                    } else {
                        const std::string k = to_lower(tokens[i].substr(0, eq));
                        double v = 0.0;
                        if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                        if (k == "area") spec.area = v;
                        else if (k == "m" || k == "mult" || k == "mfactor") spec.m_mult *= v;
                        else return line_err(line.line_no, StatusCode::InvalidArgument, "unsupported IGBT instance parameter '" + k + "'");
                    }
                }
                state.circuit.elements.push_back(std::move(spec));
                return Diagnostic::success();
            }

            if (mdef->kind == ModelDef::Kind::Vdmos) {
                core::VdmosSpec spec = mdef->vdmos_template;
                spec.id = elem_id;
                spec.d = nd;
                spec.g = ng;
                spec.s = ns;
                double v_w = w_explicit ? inst_w_m : state.options.defw.value_or(1.0e-6);
                double v_l = l_explicit ? inst_l_m : state.options.defl.value_or(1.0e-6);
                bool has_wl = w_explicit || l_explicit;
                for (std::size_t ti = 4u; ti < model_idx; ++ti) {
                    const auto n_th = state.resolve_node(tokens[ti], scope_prefix, port_map);
                    if (n_th != core::NodeId{0u}) {
                        state.circuit.elements.push_back(
                            core::ResistorSpec{elem_id + "__vdmos_th" + std::to_string(ti), n_th, core::NodeId{0u}, 1.0e12});
                    }
                }
                for (std::size_t i = model_idx + 1u; i < tokens.size(); ++i) {
                    const std::string low = to_lower(tokens[i]);
                    if (low == "off" || low == "on" || low == "thermal") continue;
                    if (low == "noiseless") {
                        spec.noiseless = true;
                        continue;
                    }
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) {
                        if (auto d = eval_value(line.line_no, tokens[i], params, spec.m_mult); !d.ok()) return d;
                    } else {
                        const std::string k = to_lower(tokens[i].substr(0, eq));
                        double v = 0.0;
                        if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                        if (k == "m" || k == "area" || k == "mult" || k == "mfactor") spec.m_mult *= v;
                        else if (k == "w") { v_w = v * state.options.scale; has_wl = true; }
                        else if (k == "l") { v_l = v * state.options.scale; has_wl = true; }
                        else if (k == "temp") spec.instance_temp_c = v;
                        else if (k == "noiseless") spec.noiseless = (v != 0.0);
                        else if (k == "dtemp" || k == "ic" || k == "ad" || k == "as" || k == "pd" || k == "ps" ||
                                 k == "nrd" || k == "nrs" || k == "nf") {
                            /* Accepted canonical ngspice/LTspice/Xyce VDMOS instance option. */
                        } else {
                            return line_err(line.line_no, StatusCode::InvalidArgument,
                                            "unsupported VDMOS instance parameter '" + k + "'");
                        }
                    }
                }
                if (mdef->vdmos_is_level18 && has_wl && v_w > 0.0 && v_l > 0.0) {
                    spec.kp_a_per_v2 *= (v_w / v_l);
                }
                state.circuit.elements.push_back(std::move(spec));
                return Diagnostic::success();
            }

            /* 4-terminal MOSFET uses tokens[4] as bulk; 5/6/7-terminal BSIM3SOI uses tokens[4]=e, tokens[5]=b. */
            const auto nb = state.resolve_node(
                (model_idx >= 6u) ? tokens[5] : tokens[4], scope_prefix, port_map);

            if (mdef->kind == ModelDef::Kind::Osdi) {
                core::OsdiInstanceSpec inst{};
                inst.id = elem_id;
                inst.library_path = mdef->osdi_library_path;
                inst.model_name = mdef->osdi_model_name;
                inst.model_params = mdef->osdi_model_params;
                inst.candidate_library_paths = mdef->osdi_candidate_libs;
                inst.terminals = {nd, ng, ns, nb};
                for (std::size_t i = model_idx + 1u; i < tokens.size(); ++i) {
                    const std::string low = to_lower(tokens[i]);
                    if (low == "off" || low == "on") continue;
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) {
                        return line_err(line.line_no, StatusCode::InvalidArgument, "expected key=value in M instance");
                    }
                    const std::string k = to_lower(tokens[i].substr(0, eq));
                    double v = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                    if (k == "w" || k == "l") v *= state.options.scale;
                    inst.instance_params.emplace_back(k, v);
                }
                state.circuit.elements.push_back(std::move(inst));
                return Diagnostic::success();
            }
            if (mdef->kind != ModelDef::Kind::Mosfet) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "model '" + tokens[model_idx] + "' is not a MOSFET/VDMOS/OSDI model");
            }
            if (model_idx >= 6u) {
                /* Weakly anchor SOI external body (tokens[4]) and optional p/t nodes if non-ground. */
                const auto n_e = state.resolve_node(tokens[4], scope_prefix, port_map);
                if (n_e.value != 0u) {
                    state.circuit.elements.push_back(
                        core::ResistorSpec{elem_id + "__soi_e", n_e, NodeId{0u}, 1.0e12});
                }
                for (std::size_t ti = 6u; ti < model_idx; ++ti) {
                    const auto n_extra = state.resolve_node(tokens[ti], scope_prefix, port_map);
                    if (n_extra.value != 0u) {
                        state.circuit.elements.push_back(
                            core::ResistorSpec{elem_id + "__soi_p" + std::to_string(ti), n_extra, NodeId{0u}, 1.0e12});
                    }
                }
            }
            core::MosfetSpec spec = mdef->mosfet_template;
            spec.id = elem_id;
            spec.d = nd;
            spec.g = ng;
            spec.s = ns;
            spec.b = nb;
            if (w_explicit) spec.w_m = inst_w_m;
            else if (state.options.defw.has_value()) spec.w_m = *state.options.defw;
            if (l_explicit) spec.l_m = inst_l_m;
            else if (state.options.defl.has_value()) spec.l_m = *state.options.defl;
            double delvto = 0.0;
            double mulu0 = 1.0;
            double inst_ad = 0.0;
            double inst_as = 0.0;
            double inst_tfin = 0.0;
            double inst_hfin = 0.0;
            double inst_nfin = 0.0;
            for (std::size_t i = model_idx + 1u; i < tokens.size(); ++i) {
                const std::string low = to_lower(tokens[i]);
                if (low == "off" || low == "on" || low == "thermal") continue;
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "expected key=value in M instance");
                }
                const std::string k = to_lower(tokens[i].substr(0, eq));
                double v = 0.0;
                if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                if (k == "ic") {
                    for (int extra = 0; extra < 2 && i + 1u < tokens.size(); ++extra) {
                        if (tokens[i + 1u].find('=') != std::string::npos) break;
                        double ic_next = 0.0;
                        if (!eval_value(line.line_no, tokens[i + 1u], params, ic_next).ok()) break;
                        ++i;
                    }
                    continue;
                }
                if (k == "w") spec.w_m = v * state.options.scale;
                else if (k == "l") spec.l_m = v * state.options.scale;
                else if (k == "m" || k == "mult" || k == "mfactor") spec.m_mult *= v;
                else if (k == "ad" || k == "adrain") inst_ad = std::max(0.0, v * state.options.scale * state.options.scale);
                else if (k == "as" || k == "asource") inst_as = std::max(0.0, v * state.options.scale * state.options.scale);
                else if (k == "tfin") inst_tfin = std::max(0.0, v);
                else if (k == "hfin") inst_hfin = std::max(0.0, v);
                else if (k == "nfin") inst_nfin = std::max(0.0, v);
                else if (k == "nf") {
                    /* In BSIM4 (ngspice / SKY130 / GF180MCU), W is total width across nf fingers;
                     * keep W total for BSIM4/BSIM3 (LEVEL 49/54) and multiply m_mult on LEVEL 1. */
                    if (spec.level == 1 && v > 0.0) spec.m_mult *= v;
                } else if (k == "delvto") delvto = v;
                else if ((k == "mulu0" || k == "factuo") && v > 0.0) mulu0 = v;
                else if (k == "pd" || k == "ps" || k == "pdrain" || k == "psource" ||
                         k == "nrd" || k == "nrs" ||
                         k == "sa" || k == "sb" || k == "sd" || k == "sc" ||
                         k == "sca" || k == "scb" || k == "scc" ||
                         k == "ngcon" || k == "temp" || k == "dtemp" || k == "geomod" || k == "rgeomod" ||
                         k == "rbodymod" || k == "rgatemod" || k == "trnqsmod" || k == "acnqsmod" ||
                         k == "min" || k == "lmin" || k == "lmax" || k == "wmin" || k == "wmax" ||
                         k == "debug" || k == "nrb" || k == "rbody" || k == "bjtoff" || k == "rth0" ||
                         k == "cth0" || k == "nbc" || k == "nseg" || k == "pdbcp" || k == "psbcp" ||
                         k == "agbcp" || k == "aebcp" || k == "vbsusr" || k == "tnodeout" || k == "soimod" ||
                         k == "frbody" || k == "delvto" || k == "mulu0" || k == "factuo" || k == "sw_et") {
                    /* Accept standard foundry BSIM3/BSIM4/BSIM3SOI/FinFET layout & STI/well-proximity instance attributes. */
                } else {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "unsupported MOSFET instance parameter '" + k + "'");
                }
            }
            if (!w_explicit && inst_nfin > 0.0) {
                const double fin_h = (inst_hfin > 0.0) ? inst_hfin : ((inst_tfin > 0.0) ? (2.0 * inst_tfin) : 20.0e-9);
                spec.w_m = std::max(10.0e-9, inst_nfin * 2.0 * fin_h);
            }
            /* Convert BSIM/SPICE3f5 JS/JSS/JSD current density (A/m^2) into junction saturation current (A). */
            if (mdef->mosfet_js_density > 0.0) {
                const double area_j = (inst_ad > 0.0 || inst_as > 0.0)
                                          ? std::max(inst_ad, inst_as)
                                          : std::max(1.0e-14, spec.w_m * 1.0e-6);
                spec.js_amps = std::clamp(mdef->mosfet_js_density * area_j, 1.0e-18, 1.0e-10);
            }
            /* Apply BSIM3v3 / BSIM4 BINUNIT L/W/P binning deltas + delvto / mulu0 instance shifts. */
            if (spec.level == 49 || spec.level == 54) {
                const auto& bd = mdef->mosfet_bin_deltas;
                const double ls = (bd.binunit == 1) ? (spec.l_m * 1.0e6) : spec.l_m;
                const double ws = (bd.binunit == 1) ? (spec.w_m * 1.0e6) : spec.w_m;
                if (ls > 0.0 && ws > 0.0) {
                    const double inv_l = 1.0 / ls;
                    const double inv_w = 1.0 / ws;
                    const double inv_lw = inv_l * inv_w;
                    auto bin_add = [&](double lp, double wp, double pp) {
                        return lp * inv_l + wp * inv_w + pp * inv_lw;
                    };
                    spec.vth0_volts += bin_add(bd.l_vth0, bd.w_vth0, bd.p_vth0);
                    const double du0 = bin_add(bd.l_u0, bd.w_u0, bd.p_u0);
                    spec.u0_m2_per_vs = std::max(1.0e-5, spec.u0_m2_per_vs + ((std::abs(du0) > 1.0) ? (du0 * 1.0e-4) : du0));
                    spec.k1_v12 += bin_add(bd.l_k1, bd.w_k1, bd.p_k1);
                    spec.k2 += bin_add(bd.l_k2, bd.w_k2, bd.p_k2);
                    spec.vsat_m_per_s = std::max(1.0e3, spec.vsat_m_per_s + bin_add(bd.l_vsat, bd.w_vsat, bd.p_vsat));
                    spec.rdsw_ohm_um = std::max(0.0, spec.rdsw_ohm_um + bin_add(bd.l_rdsw, bd.w_rdsw, bd.p_rdsw));
                    spec.pclm = std::max(0.01, spec.pclm + bin_add(bd.l_pclm, bd.w_pclm, bd.p_pclm));
                    spec.eta0 += bin_add(bd.l_eta0, bd.w_eta0, bd.p_eta0);
                    spec.voff_volts += bin_add(bd.l_voff, bd.w_voff, bd.p_voff);
                    spec.nfactor = std::max(0.1, spec.nfactor + bin_add(bd.l_nfactor, bd.w_nfactor, bd.p_nfactor));
                    spec.ua_m_per_v += bin_add(bd.l_ua, bd.w_ua, bd.p_ua);
                    spec.ub_m2_per_v2 += bin_add(bd.l_ub, bd.w_ub, bd.p_ub);
                    spec.uc_m_per_v2 += bin_add(bd.l_uc, bd.w_uc, bd.p_uc);
                }
            }
            spec.vth0_volts += delvto;
            spec.u0_m2_per_vs *= mulu0;
            state.circuit.elements.push_back(std::move(spec));
            return Diagnostic::success();
        }
        case 'N': {
            /* ngspice / IHP SG13G2 OSDI Verilog-A device instance:
             *   N<id> t1 t2 [t3 t4 ...] <osdi_model_name> [param=val ...] */
            if (auto d = req_tokens(4u, "OSDI N-device"); !d.ok()) return d;
            std::size_t split = tokens.size();
            for (std::size_t i = 1u; i < tokens.size(); ++i) {
                if (to_lower(tokens[i]) == "params:" || tokens[i].find('=') != std::string::npos) {
                    split = i;
                    break;
                }
            }
            if (split < 3u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "N instance missing OSDI model name");
            }
            const std::string mname = to_lower(tokens[split - 1u]);
            double eff_w_m = 1.0e-6;
            double eff_l_m = 1.0e-6;
            std::vector<std::pair<std::string, double>> inst_params;
            for (std::size_t i = split; i < tokens.size(); ++i) {
                const std::string low = to_lower(tokens[i]);
                if (low == "params:" || low == "off" || low == "on") continue;
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "expected key=value in N instance");
                }
                const std::string k = to_lower(tokens[i].substr(0, eq));
                double v = 0.0;
                if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                if (k == "w") { v *= state.options.scale; eff_w_m = v; }
                else if (k == "l") { v *= state.options.scale; eff_l_m = v; }
                inst_params.emplace_back(k, v);
            }
            const ModelDef* mdef = state.resolve_model(mname, eff_l_m, eff_w_m);
            if (mdef != nullptr && mdef->kind == ModelDef::Kind::Diode && split >= 4u) {
                core::DiodeSpec spec = mdef->diode_template;
                spec.id = elem_id;
                spec.p = state.resolve_node(tokens[1], scope_prefix, port_map);
                spec.n = state.resolve_node(tokens[2], scope_prefix, port_map);
                for (const auto& [k, v] : inst_params) {
                    if (k == "ab" && v > 0.0) {
                        spec.area = std::clamp(v / 1.0e-9, 1.0e-6, 1.0e6);
                    } else if (k == "m" || k == "mult" || k == "mfactor") {
                        spec.area *= v;
                    }
                }
                state.circuit.elements.push_back(std::move(spec));
                return Diagnostic::success();
            }
            if (mdef == nullptr || mdef->kind != ModelDef::Kind::Osdi) {
                return line_err(line.line_no, StatusCode::InvalidArgument,
                                "unresolved OSDI .MODEL '" + tokens[split - 1u] + "' for N element");
            }
            core::OsdiInstanceSpec inst{};
            inst.id = elem_id;
            inst.library_path = mdef->osdi_library_path;
            inst.model_name = mdef->osdi_model_name;
            inst.model_params = mdef->osdi_model_params;
            inst.candidate_library_paths = mdef->osdi_candidate_libs;
            for (std::size_t i = 1u; i + 1u < split; ++i) {
                inst.terminals.push_back(state.resolve_node(tokens[i], scope_prefix, port_map));
            }
            inst.instance_params = std::move(inst_params);
            state.circuit.elements.push_back(std::move(inst));
            return Diagnostic::success();
        }
        case 'Q': {
            if (auto d = req_tokens(5u, "BJT"); !d.ok()) return d;
            /* Support 3-terminal Q c b e model, 4-terminal Q c b e ns model, and 5-terminal VBIC Q c b e ns dt model. */
            std::size_t model_idx = 4u;
            for (std::size_t idx = 4u; idx <= 6u && idx < tokens.size(); ++idx) {
                if (tokens[idx].find('=') != std::string::npos) break;
                if (state.models.find(to_lower(tokens[idx])) != state.models.end()) {
                    model_idx = idx;
                    break;
                }
            }
            const std::string mname = to_lower(tokens[model_idx]);
            const auto mit = state.models.find(mname);
            if (mit == state.models.end()) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "unresolved BJT .MODEL '" + tokens[model_idx] + "'");
            }
            const auto nc = state.resolve_node(tokens[1], scope_prefix, port_map);
            const auto nb = state.resolve_node(tokens[2], scope_prefix, port_map);
            const auto ne = state.resolve_node(tokens[3], scope_prefix, port_map);
            if (mit->second.kind == ModelDef::Kind::Osdi) {
                core::OsdiInstanceSpec inst{};
                inst.id = elem_id;
                inst.library_path = mit->second.osdi_library_path;
                inst.model_name = mit->second.osdi_model_name;
                inst.model_params = mit->second.osdi_model_params;
                inst.candidate_library_paths = mit->second.osdi_candidate_libs;
                inst.terminals = {nc, nb, ne};
                for (std::size_t ti = 4u; ti < model_idx; ++ti) {
                    inst.terminals.push_back(state.resolve_node(tokens[ti], scope_prefix, port_map));
                }
                for (std::size_t i = model_idx + 1u; i < tokens.size(); ++i) {
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) {
                        const std::string low = to_lower(tokens[i]);
                        if (low == "off" || low == "on") continue;
                        double area_v = 1.0;
                        if (auto d = eval_value(line.line_no, tokens[i], params, area_v); !d.ok()) return d;
                        inst.instance_params.emplace_back("area", area_v);
                    } else {
                        double v = 0.0;
                        if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                        inst.instance_params.emplace_back(to_lower(tokens[i].substr(0, eq)), v);
                    }
                }
                state.circuit.elements.push_back(std::move(inst));
                return Diagnostic::success();
            }
            if (mit->second.kind == ModelDef::Kind::Igbt) {
                core::IgbtSpec spec = mit->second.igbt_template;
                spec.id = elem_id;
                spec.c = nc;
                spec.g = nb;
                spec.e = ne;
                for (std::size_t i = model_idx + 1u; i < tokens.size(); ++i) {
                    const std::string low = to_lower(tokens[i]);
                    if (low == "off" || low == "on") continue;
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) {
                        if (auto d = eval_value(line.line_no, tokens[i], params, spec.area); !d.ok()) return d;
                    } else {
                        const std::string k = to_lower(tokens[i].substr(0, eq));
                        double v = 0.0;
                        if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                        if (k == "area") spec.area = v;
                        else if (k == "m" || k == "mult" || k == "mfactor") spec.m_mult *= v;
                        else return line_err(line.line_no, StatusCode::InvalidArgument, "unsupported IGBT instance parameter '" + k + "'");
                    }
                }
                state.circuit.elements.push_back(std::move(spec));
                return Diagnostic::success();
            }
            if (mit->second.kind == ModelDef::Kind::Thyristor) {
                core::ThyristorSpec spec = mit->second.thyristor_template;
                spec.id = elem_id;
                spec.a = nc;
                spec.g = nb;
                spec.k = ne;
                for (std::size_t i = model_idx + 1u; i < tokens.size(); ++i) {
                    const std::string low = to_lower(tokens[i]);
                    if (low == "off" || low == "on") continue;
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) {
                        if (auto d = eval_value(line.line_no, tokens[i], params, spec.area); !d.ok()) return d;
                    } else {
                        const std::string k = to_lower(tokens[i].substr(0, eq));
                        double v = 0.0;
                        if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                        if (k == "area") spec.area = v;
                        else if (k == "m" || k == "mult" || k == "mfactor") spec.m_mult *= v;
                        else return line_err(line.line_no, StatusCode::InvalidArgument, "unsupported SCR/TRIAC instance parameter '" + k + "'");
                    }
                }
                state.circuit.elements.push_back(std::move(spec));
                return Diagnostic::success();
            }
            if (mit->second.kind != ModelDef::Kind::Bjt) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "model '" + tokens[model_idx] + "' is not a BJT/IGBT/SCR/TRIAC/OSDI model");
            }
            core::BjtSpec spec = mit->second.bjt_template;
            spec.id = elem_id;
            spec.c = nc;
            spec.b = nb;
            spec.e = ne;
            if (model_idx >= 5u) {
                spec.s = state.resolve_node(tokens[4], scope_prefix, port_map);
                if (model_idx == 5u && spec.s != core::NodeId{0u} && spec.cjs_farads == 0.0) {
                    state.circuit.elements.push_back(
                        core::ResistorSpec{elem_id + "__vbic_s", spec.s, core::NodeId{0u}, 1.0e12});
                }
                for (std::size_t ti = 5u; ti < model_idx; ++ti) {
                    const auto n_dt = state.resolve_node(tokens[ti], scope_prefix, port_map);
                    if (n_dt != core::NodeId{0u}) {
                        state.circuit.elements.push_back(
                            core::ResistorSpec{elem_id + "__vbic_dt" + std::to_string(ti), n_dt, core::NodeId{0u}, 1.0e12});
                    }
                }
            }
            for (std::size_t i = model_idx + 1u; i < tokens.size(); ++i) {
                const std::string low = to_lower(tokens[i]);
                if (low == "off" || low == "on") continue;
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    if (auto d = eval_value(line.line_no, tokens[i], params, spec.area); !d.ok()) return d;
                } else {
                    const std::string k = to_lower(tokens[i].substr(0, eq));
                    double v = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                    if (k == "area") spec.area = v;
                    else if (k == "m" || k == "mult" || k == "mfactor") spec.m_mult *= v;
                    else if (k == "temp" || k == "dtemp" || k == "tref" || k == "ic" ||
                             k == "sw_et" || k == "sw_noise" || k == "selft" || k == "scale") {
                        /* Accepted canonical SPICE/VBIC/HICUM BJT instance parameter. */
                    }
                    else return line_err(line.line_no, StatusCode::InvalidArgument, "unsupported BJT instance parameter '" + k + "'");
                }
            }
            state.circuit.elements.push_back(std::move(spec));
            return Diagnostic::success();
        }
        case 'J': {
            if (auto d = req_tokens(5u, "JFET"); !d.ok()) return d;
            const std::string mname = to_lower(tokens[4]);
            const auto mit = state.models.find(mname);
            if (mit == state.models.end()) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "unresolved JFET .MODEL '" + tokens[4] + "'");
            }
            const auto nd = state.resolve_node(tokens[1], scope_prefix, port_map);
            const auto ng = state.resolve_node(tokens[2], scope_prefix, port_map);
            const auto ns = state.resolve_node(tokens[3], scope_prefix, port_map);
            if (mit->second.kind == ModelDef::Kind::Osdi) {
                core::OsdiInstanceSpec inst{};
                inst.id = elem_id;
                inst.library_path = mit->second.osdi_library_path;
                inst.model_name = mit->second.osdi_model_name;
                inst.model_params = mit->second.osdi_model_params;
                inst.candidate_library_paths = mit->second.osdi_candidate_libs;
                inst.terminals = {nd, ng, ns};
                state.circuit.elements.push_back(std::move(inst));
                return Diagnostic::success();
            }
            if (mit->second.kind != ModelDef::Kind::Jfet) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "model '" + tokens[4] + "' is not a JFET/OSDI model");
            }
            core::JfetSpec spec = mit->second.jfet_template;
            spec.id = elem_id;
            spec.d = nd;
            spec.g = ng;
            spec.s = ns;
            for (std::size_t i = 5u; i < tokens.size(); ++i) {
                const std::string low = to_lower(tokens[i]);
                if (low == "off" || low == "on") continue;
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    if (auto d = eval_value(line.line_no, tokens[i], params, spec.area); !d.ok()) return d;
                } else {
                    const std::string k = to_lower(tokens[i].substr(0, eq));
                    double v = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                    if (k == "area") spec.area = v;
                    else if (k == "m" || k == "mult" || k == "mfactor") spec.m_mult *= v;
                    else if (k == "temp" || k == "dtemp" || k == "w" || k == "l" || k == "ic") {
                        /* Accepted canonical SPICE/Xyce JFET instance parameter. */
                    }
                    else return line_err(line.line_no, StatusCode::InvalidArgument, "unsupported JFET instance parameter '" + k + "'");
                }
            }
            state.circuit.elements.push_back(std::move(spec));
            return Diagnostic::success();
        }
        case 'Z': {
            if (auto d = req_tokens(5u, "MESFET/IGBT/SCR/TRIAC"); !d.ok()) return d;
            const std::string mname = to_lower(tokens[4]);
            const auto mit = state.models.find(mname);
            if (mit == state.models.end()) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "unresolved MESFET/IGBT/SCR/TRIAC .MODEL '" + tokens[4] + "'");
            }
            const auto nd = state.resolve_node(tokens[1], scope_prefix, port_map);
            const auto ng = state.resolve_node(tokens[2], scope_prefix, port_map);
            const auto ns = state.resolve_node(tokens[3], scope_prefix, port_map);
            if (mit->second.kind == ModelDef::Kind::Osdi) {
                core::OsdiInstanceSpec inst{};
                inst.id = elem_id;
                inst.library_path = mit->second.osdi_library_path;
                inst.model_name = mit->second.osdi_model_name;
                inst.model_params = mit->second.osdi_model_params;
                inst.candidate_library_paths = mit->second.osdi_candidate_libs;
                inst.terminals = {nd, ng, ns};
                for (std::size_t i = 5u; i < tokens.size(); ++i) {
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) {
                        const std::string low = to_lower(tokens[i]);
                        if (low == "off" || low == "on") continue;
                        double area_v = 1.0;
                        if (auto d = eval_value(line.line_no, tokens[i], params, area_v); !d.ok()) return d;
                        inst.instance_params.emplace_back("area", area_v);
                    } else {
                        double v = 0.0;
                        if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                        inst.instance_params.emplace_back(to_lower(tokens[i].substr(0, eq)), v);
                    }
                }
                state.circuit.elements.push_back(std::move(inst));
                return Diagnostic::success();
            }
            if (mit->second.kind == ModelDef::Kind::Igbt) {
                core::IgbtSpec spec = mit->second.igbt_template;
                spec.id = elem_id;
                spec.c = nd;
                spec.g = ng;
                spec.e = ns;
                for (std::size_t i = 5u; i < tokens.size(); ++i) {
                    const std::string low = to_lower(tokens[i]);
                    if (low == "off" || low == "on") continue;
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) {
                        if (auto d = eval_value(line.line_no, tokens[i], params, spec.area); !d.ok()) return d;
                    } else {
                        const std::string k = to_lower(tokens[i].substr(0, eq));
                        double v = 0.0;
                        if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                        if (k == "area") spec.area = v;
                        else if (k == "m" || k == "mult" || k == "mfactor") spec.m_mult *= v;
                        else return line_err(line.line_no, StatusCode::InvalidArgument, "unsupported IGBT instance parameter '" + k + "'");
                    }
                }
                state.circuit.elements.push_back(std::move(spec));
                return Diagnostic::success();
            }
            if (mit->second.kind == ModelDef::Kind::Thyristor) {
                core::ThyristorSpec spec = mit->second.thyristor_template;
                spec.id = elem_id;
                spec.a = nd;
                spec.g = ng;
                spec.k = ns;
                for (std::size_t i = 5u; i < tokens.size(); ++i) {
                    const std::string low = to_lower(tokens[i]);
                    if (low == "off" || low == "on") continue;
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) {
                        if (auto d = eval_value(line.line_no, tokens[i], params, spec.area); !d.ok()) return d;
                    } else {
                        const std::string k = to_lower(tokens[i].substr(0, eq));
                        double v = 0.0;
                        if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                        if (k == "area") spec.area = v;
                        else if (k == "m" || k == "mult" || k == "mfactor") spec.m_mult *= v;
                        else return line_err(line.line_no, StatusCode::InvalidArgument, "unsupported SCR/TRIAC instance parameter '" + k + "'");
                    }
                }
                state.circuit.elements.push_back(std::move(spec));
                return Diagnostic::success();
            }
            if (mit->second.kind != ModelDef::Kind::Mesfet) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "model '" + tokens[4] + "' is not a MESFET/IGBT/SCR/TRIAC/OSDI model");
            }
            core::MesfetSpec spec = mit->second.mesfet_template;
            spec.id = elem_id;
            spec.d = nd;
            spec.g = ng;
            spec.s = ns;
            for (std::size_t i = 5u; i < tokens.size(); ++i) {
                const std::string low = to_lower(tokens[i]);
                if (low == "off" || low == "on") continue;
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    if (auto d = eval_value(line.line_no, tokens[i], params, spec.area); !d.ok()) return d;
                } else {
                    const std::string k = to_lower(tokens[i].substr(0, eq));
                    double v = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                    if (k == "area") spec.area = v;
                    else if (k == "m" || k == "mult" || k == "mfactor") spec.m_mult *= v;
                    else if (k == "l" || k == "w" || k == "temp" || k == "dtemp" || k == "ts" || k == "td" || k == "ic") {
                        /* Accepted canonical SPICE3f5/ngspice MESFET geometry/temperature/IC instance parameter. */
                    }
                    else return line_err(line.line_no, StatusCode::InvalidArgument, "unsupported MESFET instance parameter '" + k + "'");
                }
            }
            state.circuit.elements.push_back(std::move(spec));
            return Diagnostic::success();
        }
        case 'X': {
            if (auto d = req_tokens(2u, "Subcircuit/OSDI instance"); !d.ok()) return d;
            /* Separate optional PARAMS: or trailing key=value overrides. */
            std::size_t split = tokens.size();
            for (std::size_t i = 1u; i < tokens.size(); ++i) {
                if (to_lower(tokens[i]) == "params:" || tokens[i].find('=') != std::string::npos) {
                    split = i;
                    break;
                }
            }
            if (split < 2u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "X instance missing subcircuit or model name");
            }
            const std::string target_name = to_lower(tokens[split - 1u]);
            std::vector<std::pair<std::string, std::string>> inst_kv;
            for (std::size_t i = split; i < tokens.size(); ++i) {
                if (to_lower(tokens[i]) == "params:") continue;
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "expected key=value override in X instance");
                }
                inst_kv.emplace_back(to_lower(tokens[i].substr(0, eq)), tokens[i].substr(eq + 1u));
            }

            /* 1. Check OSDI .MODEL first. */
            if (const auto mit = state.models.find(target_name);
                mit != state.models.end() && mit->second.kind == ModelDef::Kind::Osdi) {
                core::OsdiInstanceSpec inst{};
                inst.id = elem_id;
                inst.library_path = mit->second.osdi_library_path;
                inst.model_name = mit->second.osdi_model_name;
                inst.model_params = mit->second.osdi_model_params;
                inst.candidate_library_paths = mit->second.osdi_candidate_libs;
                for (std::size_t i = 1u; i + 1u < split; ++i) {
                    inst.terminals.push_back(state.resolve_node(tokens[i], scope_prefix, port_map));
                }
                for (const auto& [k, v_str] : inst_kv) {
                    double v = 0.0;
                    if (auto d = eval_value(line.line_no, v_str, params, v); !d.ok()) return d;
                    inst.instance_params.emplace_back(k, v);
                }
                state.circuit.elements.push_back(std::move(inst));
                return Diagnostic::success();
            }

            /* 1b. Check .VA / .HDL Verilog-AMS modules. */
            if (const auto vit = state.vams_modules.find(target_name); vit != state.vams_modules.end()) {
                core::VamsInstanceSpec inst{};
                inst.id = elem_id;
                inst.file_path = vit->second.first;
                inst.module_name = vit->second.second;
                for (std::size_t i = 1u; i + 1u < split; ++i) {
                    inst.ports.push_back(state.resolve_node(tokens[i], scope_prefix, port_map));
                }
                if (const auto vp = params.find("vcc"); vp != params.end() && vp->second > 0.0) {
                    inst.vdd_volts = vp->second;
                } else if (const auto vd = params.find("vdd"); vd != params.end() && vd->second > 0.0) {
                    inst.vdd_volts = vd->second;
                }
                for (const auto& [k, v_str] : inst_kv) {
                    double v = 0.0;
                    const bool quoted = (v_str.size() >= 2u &&
                                         ((v_str.front() == '"' && v_str.back() == '"') ||
                                          (v_str.front() == '\'' && v_str.back() == '\'')));
                    if (!quoted && eval_value(line.line_no, v_str, params, v).ok()) {
                        inst.num_params.emplace_back(k, v);
                        if (k == "vcc" || k == "vdd") inst.vdd_volts = v;
                    } else {
                        inst.str_params.emplace_back(k, unquote(v_str));
                    }
                }
                state.circuit.elements.push_back(std::move(inst));
                return Diagnostic::success();
            }

            /* 2. Otherwise instantiate .SUBCKT hierarchically. */
            const auto sit = state.subckts.find(target_name);
            if (sit == state.subckts.end()) {
                if ((target_name == "juncap200" || target_name == "juncap") && split == 4u) {
                    core::DiodeSpec spec{};
                    spec.id = elem_id;
                    spec.p = state.resolve_node(tokens[1], scope_prefix, port_map);
                    spec.n = state.resolve_node(tokens[2], scope_prefix, port_map);
                    spec.is_amps = 1.0e-14;
                    spec.n_emission = 1.0;
                    spec.cjo_farads = 1.0e-12;
                    spec.gmin_siemens = 0.0;
                    for (const auto& [k, v_str] : inst_kv) {
                        double v = 0.0;
                        if (eval_value(line.line_no, v_str, params, v).ok() && k == "ab" && v > 0.0) {
                            spec.area = std::clamp(v / 1.0e-9, 1.0e-6, 1.0e6);
                        }
                    }
                    state.circuit.elements.push_back(std::move(spec));
                    return Diagnostic::success();
                }
                return line_err(line.line_no, StatusCode::InvalidArgument, "unresolved .SUBCKT or OSDI model '" + tokens[split - 1u] + "'");
            }
            const SubcktDef& def = sit->second;
            const std::size_t n_conns = split - 2u;
            const std::size_t max_ports = def.ports.size() + def.optional_ports.size();
            if (n_conns < def.ports.size() || n_conns > max_ports) {
                return line_err(line.line_no, StatusCode::InvalidArgument,
                                "subcircuit '" + def.name + "' expects " + std::to_string(def.ports.size()) +
                                    (def.optional_ports.empty() ? "" : (".." + std::to_string(max_ports))) +
                                    " ports, got " + std::to_string(n_conns));
            }
            if (state.subckt_stack.size() >= state.parse_opts.max_subckt_depth) {
                return line_err(line.line_no, StatusCode::ResourceExhausted, "subcircuit nesting depth exceeded");
            }
            if (std::find(state.subckt_stack.begin(), state.subckt_stack.end(), target_name) !=
                state.subckt_stack.end()) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "cyclic .SUBCKT instantiation of '" + def.name + "'");
            }

            PortMap child_ports;
            for (std::size_t i = 0; i < def.ports.size(); ++i) {
                child_ports[def.ports[i]] = state.resolve_node_name(tokens[1u + i], scope_prefix, port_map);
            }
            for (std::size_t j = 0; j < def.optional_ports.size(); ++j) {
                const std::size_t ci = def.ports.size() + j;
                if (ci < n_conns) {
                    child_ports[def.optional_ports[j].first] =
                        state.resolve_node_name(tokens[1u + ci], scope_prefix, port_map);
                } else {
                    const PortMap empty_pm;
                    child_ports[def.optional_ports[j].first] =
                        state.resolve_node_name(def.optional_ports[j].second, "", empty_pm);
                }
            }

            ParamMap child_params = params;
            ParamMap inst_overrides;
            for (const auto& [k, v_str] : inst_kv) {
                double v = 0.0;
                if (auto d = eval_value(line.line_no, v_str, params, v); !d.ok()) return d;
                inst_overrides[k] = v;
            }
            for (const auto& [k, v_str] : def.default_params) {
                if (const auto oit = inst_overrides.find(k); oit != inst_overrides.end()) {
                    child_params[k] = oit->second;
                } else {
                    double v = 0.0;
                    if (auto d = eval_value(line.line_no, v_str, child_params, v); !d.ok()) return d;
                    child_params[k] = v;
                }
            }
            for (const auto& [k, v] : inst_overrides) {
                child_params[k] = v;
            }

            const std::string prev_base = state.parse_opts.base_dir;
            if (!def.base_dir.empty()) state.parse_opts.base_dir = def.base_dir;
            state.subckt_stack.push_back(target_name);
            const auto d = elaborate_lines(def.body, elem_id, child_ports, child_params, state);
            state.subckt_stack.pop_back();
            state.parse_opts.base_dir = prev_base;
            return d;
        }
        case 'O':
        case 'Y': {
            /* Xyce YADC / YDAC devices:
             *   YADC <inst> <in> <ref> <model> [R=...] [WIDTH=...]
             *   YDAC <inst> <out> <ref> <model> [R=...] [WIDTH=...] */
            if (tokens.size() >= 5u && (to_lower(raw_name) == "yadc" || to_lower(raw_name) == "ydac")) {
                const bool is_adc = (to_lower(raw_name) == "yadc");
                const std::string y_id = ElaboratorState::scoped_id(raw_name + "_" + tokens[1], scope_prefix);
                const NodeId n_sig = state.resolve_node(tokens[2], scope_prefix, port_map);
                const NodeId n_ref = state.resolve_node(tokens[3], scope_prefix, port_map);
                double r_load = is_adc ? 1.0e12 : 1.0e3;
                for (std::size_t i = 5u; i < tokens.size(); ++i) {
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) continue;
                    const std::string k = to_lower(tokens[i].substr(0u, eq));
                    double v = 0.0;
                    if (eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v).ok() && k == "r" && v > 0.0) {
                        r_load = v;
                    }
                }
                if (n_sig.value != n_ref.value) {
                    state.circuit.elements.push_back(core::ResistorSpec{y_id + "__r", n_sig, n_ref, r_load});
                }
                return Diagnostic::success();
            }
            /* Xyce YDELAY device:
             *   YDELAY <inst> <out+> <out-> <in+> <in-> TD=<delay> [gain=...] [v0=...] [ic=...] */
            if (tokens.size() >= 6u && to_lower(raw_name) == "ydelay") {
                const std::string y_id = ElaboratorState::scoped_id(raw_name + "_" + tokens[1], scope_prefix);
                const NodeId n_out_p = state.resolve_node(tokens[2], scope_prefix, port_map);
                const NodeId n_out_n = state.resolve_node(tokens[3], scope_prefix, port_map);
                const NodeId n_in_p = state.resolve_node(tokens[4], scope_prefix, port_map);
                const NodeId n_in_n = state.resolve_node(tokens[5], scope_prefix, port_map);
                double td = 0.0;
                double gain = 1.0;
                for (std::size_t i = 6u; i < tokens.size(); ++i) {
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) continue;
                    const std::string k = to_lower(tokens[i].substr(0u, eq));
                    double v = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                    if (k == "td" || k == "delay") td = std::max(0.0, v);
                    else if (k == "gain") gain = v;
                    /* v0 / ic accepted as initial history qualifiers */
                }
                NodeId delay_in = n_in_p;
                NodeId delay_out = n_out_p;
                if (n_in_n.value != 0u) {
                    delay_in = state.circuit.get_or_add_node(y_id + "__in");
                    state.circuit.elements.push_back(core::VcvsSpec{
                        y_id + "__vinbuf", delay_in, NodeId{0u}, n_in_p, n_in_n, gain});
                    state.circuit.elements.push_back(core::ResistorSpec{
                        y_id + "__rin", delay_in, NodeId{0u}, 1.0e12});
                } else if (gain != 1.0) {
                    delay_in = state.circuit.get_or_add_node(y_id + "__in");
                    state.circuit.elements.push_back(core::VcvsSpec{
                        y_id + "__vinbuf", delay_in, NodeId{0u}, n_in_p, NodeId{0u}, gain});
                    state.circuit.elements.push_back(core::ResistorSpec{
                        y_id + "__rin", delay_in, NodeId{0u}, 1.0e12});
                }
                if (n_out_n.value != 0u) {
                    delay_out = state.circuit.get_or_add_node(y_id + "__out");
                    state.circuit.elements.push_back(core::VcvsSpec{
                        y_id + "__voutbuf", n_out_p, n_out_n, delay_out, NodeId{0u}, 1.0});
                    state.circuit.elements.push_back(core::ResistorSpec{
                        y_id + "__rout", delay_out, NodeId{0u}, 1.0e12});
                }
                core::XspiceAnalogSpec dspec{};
                dspec.id = y_id;
                dspec.kind = core::XspiceAnalogKind::Delay;
                dspec.ports = {delay_in, delay_out};
                dspec.port_is_null = {false, false};
                dspec.num_params["delay"] = td;
                state.circuit.elements.push_back(std::move(dspec));
                return Diagnostic::success();
            }
            /* Xyce YTRANSLINE lumped RLCG transmission line:
             *   YTRANSLINE <inst> <n1> <n2> <transline_model> [len=...] [lumps=...] */
            if (tokens.size() >= 5u && to_lower(raw_name) == "ytransline") {
                const std::string y_id = ElaboratorState::scoped_id(raw_name + "_" + tokens[1], scope_prefix);
                const NodeId n1 = state.resolve_node(tokens[2], scope_prefix, port_map);
                const NodeId n2 = state.resolve_node(tokens[3], scope_prefix, port_map);
                const auto mit = state.models.find(to_lower(tokens[4]));
                if (mit == state.models.end() || mit->second.kind != ModelDef::Kind::Transline) {
                    return line_err(line.line_no, StatusCode::InvalidArgument,
                                    "model '" + tokens[4] + "' is not a TRANSLINE model");
                }
                TranslineModelParams tp = mit->second.transline_params;
                for (std::size_t i = 5u; i < tokens.size(); ++i) {
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) continue;
                    const std::string k = to_lower(tokens[i].substr(0u, eq));
                    double v = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                    if (k == "len" || k == "length") tp.length_m = std::max(0.0, v);
                    else if (k == "lumps" || k == "nsegs" || k == "sections") {
                        tp.lumps = static_cast<std::size_t>(std::clamp(std::llround(v), 1LL, 2048LL));
                    }
                }
                const std::size_t n_eff = std::clamp<std::size_t>(tp.lumps, 1u, 64u);
                const double dx = tp.length_m / static_cast<double>(n_eff);
                const double r_seg = tp.r_per_m * dx;
                const double l_seg = tp.l_per_m * dx;
                const double g_seg = tp.g_per_m * dx;
                const double c_seg = tp.c_per_m * dx;
                const NodeId ref{0u};
                auto add_shunt_tl = [&](NodeId nd, double scale, const std::string& tag) {
                    if (c_seg * scale > 0.0) {
                        state.circuit.elements.push_back(core::CapacitorSpec{y_id + "_c_" + tag, nd, ref, c_seg * scale, std::nullopt});
                    }
                    if (g_seg * scale > 0.0) {
                        state.circuit.elements.push_back(core::ResistorSpec{y_id + "_g_" + tag, nd, ref, 1.0 / (g_seg * scale)});
                    }
                };
                add_shunt_tl(n1, 0.5, "in");
                NodeId prev = n1;
                for (std::size_t s = 0u; s < n_eff; ++s) {
                    const NodeId next = (s + 1u == n_eff) ? n2 : state.circuit.get_or_add_node(y_id + "_s" + std::to_string(s + 1u));
                    const std::string tag = std::to_string(s);
                    NodeId mid = prev;
                    if (r_seg > 0.0 && l_seg > 0.0) {
                        mid = state.circuit.get_or_add_node(y_id + "_m" + tag);
                        state.circuit.elements.push_back(core::ResistorSpec{y_id + "_r" + tag, prev, mid, r_seg});
                        state.circuit.elements.push_back(core::InductorSpec{y_id + "_l" + tag, mid, next, l_seg, std::nullopt});
                    } else if (r_seg > 0.0) {
                        state.circuit.elements.push_back(core::ResistorSpec{y_id + "_r" + tag, prev, next, r_seg});
                    } else if (l_seg > 0.0) {
                        state.circuit.elements.push_back(core::InductorSpec{y_id + "_l" + tag, prev, next, l_seg, std::nullopt});
                    } else {
                        state.circuit.elements.push_back(core::ResistorSpec{y_id + "_z" + tag, prev, next, 1.0e-6});
                    }
                    if (s + 1u < n_eff) add_shunt_tl(next, 1.0, tag);
                    prev = next;
                }
                add_shunt_tl(n2, 0.5, "out");
                return Diagnostic::success();
            }
            /* Xyce YLIN Touchstone linear multiport network:
             *   YLIN <inst> <p1> <ref1> [<p2> <ref2> ...] <lin_model> */
            if (tokens.size() >= 4u && to_lower(raw_name) == "ylin") {
                std::size_t m_idx = tokens.size();
                while (m_idx > 3u && tokens[m_idx - 1u].find('=') != std::string::npos) --m_idx;
                const std::string m_tok = tokens[m_idx - 1u];
                const auto mit = state.models.find(to_lower(m_tok));
                if (mit == state.models.end() || mit->second.kind != ModelDef::Kind::Lin) {
                    return line_err(line.line_no, StatusCode::InvalidArgument,
                                    "model '" + m_tok + "' is not a LIN Touchstone model");
                }
                const YlinModelParams& yp = mit->second.lin_params;
                const std::size_t n_nodes = m_idx - 3u;
                if (yp.n_ports == 0u || n_nodes != 2u * yp.n_ports) {
                    return line_err(line.line_no, StatusCode::InvalidArgument,
                                    "YLIN '" + tokens[1] + "' expects " + std::to_string(2u * yp.n_ports) +
                                        " nodes for " + std::to_string(yp.n_ports) + "-port Touchstone model, got " +
                                        std::to_string(n_nodes));
                }
                const std::string y_id = ElaboratorState::scoped_id(raw_name + "_" + tokens[1], scope_prefix);
                std::vector<std::pair<NodeId, NodeId>> ports;
                ports.reserve(yp.n_ports);
                for (std::size_t p = 0u; p < yp.n_ports; ++p) {
                    ports.emplace_back(
                        state.resolve_node(tokens[2u + 2u * p], scope_prefix, port_map),
                        state.resolve_node(tokens[3u + 2u * p], scope_prefix, port_map));
                }
                for (std::size_t i = 0u; i < yp.n_ports; ++i) {
                    for (std::size_t j = 0u; j < yp.n_ports; ++j) {
                        const double gij = yp.dc_y[i * yp.n_ports + j];
                        if (std::abs(gij) <= 1.0e-18) continue;
                        if (ports[i].first.value == ports[i].second.value ||
                            ports[j].first.value == ports[j].second.value) {
                            continue;
                        }
                        state.circuit.elements.push_back(core::VccsSpec{
                            y_id + "_y" + std::to_string(i) + "_" + std::to_string(j),
                            ports[i].first, ports[i].second, ports[j].first, ports[j].second, gij});
                    }
                }
                return Diagnostic::success();
            }
            /* Xyce Y-device digital gate aliases:
             *   Y<BUF|INV|NOT|AND|NAND|OR|NOR|XOR|XNOR> <inst> <dgnd> <dpwr> <in1...> <out> <dig_model> */
            if (tokens.size() >= 7u && (raw_name[0] == 'Y' || raw_name[0] == 'y')) {
                const std::string ygate = to_lower(raw_name.substr(1u));
                const auto dmit = state.models.find(to_lower(tokens.back()));
                if (is_xyce_dig_gate_name(ygate) &&
                    dmit != state.models.end() && dmit->second.kind == ModelDef::Kind::XyceDig) {
                    const std::string y_id = ElaboratorState::scoped_id(raw_name + "_" + tokens[1], scope_prefix);
                    std::vector<std::string> in_toks(tokens.begin() + 4, tokens.end() - 2);
                    return elaborate_xyce_dig_gate(
                        line.line_no, y_id, ygate, tokens[3], tokens[2], in_toks,
                        tokens[tokens.size() - 2u], dmit->second.xyce_dig_params,
                        scope_prefix, port_map, state);
                }
            }
            /* Lossy transmission line (LTRA/TXL): O<id> p1 n1 p2 n2 <model> [LEN=...] [NSEGS=...] */
            if (auto d = req_tokens(6u, "Lossy transmission line"); !d.ok()) return d;
            const NodeId p1 = state.resolve_node(tokens[1], scope_prefix, port_map);
            const NodeId n1 = state.resolve_node(tokens[2], scope_prefix, port_map);
            const NodeId p2 = state.resolve_node(tokens[3], scope_prefix, port_map);
            const NodeId n2 = state.resolve_node(tokens[4], scope_prefix, port_map);
            (void)n2; /* Reference return node shares n1 for unbalanced lumped RLGC ladder */
            const auto mit = state.models.find(to_lower(tokens[5]));
            if (mit == state.models.end() || mit->second.kind != ModelDef::Kind::Ltra) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "model '" + tokens[5] + "' is not an LTRA/TXL model");
            }
            LtraModelParams lp = mit->second.ltra_params;
            for (std::size_t i = 6u; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) continue;
                const std::string k = to_lower(tokens[i].substr(0, eq));
                double v = 0.0;
                if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                if (k == "len" || k == "length") lp.length_m = v;
                else if (k == "nsegs" || k == "nseg" || k == "sections") {
                    lp.nsegs = static_cast<std::size_t>(std::clamp(std::llround(v), 1LL, 256LL));
                }
            }
            const std::size_t nsegs = std::max<std::size_t>(1u, lp.nsegs);
            const double dx = lp.length_m / static_cast<double>(nsegs);
            const double r_seg = lp.r_per_m * dx;
            const double l_seg = lp.l_per_m * dx;
            const double g_seg = lp.g_per_m * dx;
            const double c_seg = lp.c_per_m * dx;
            const NodeId ref = n1;

            auto add_shunt = [&](NodeId nd, double scale, const std::string& tag) {
                if (c_seg * scale > 0.0) {
                    state.circuit.elements.push_back(core::CapacitorSpec{elem_id + "_c_" + tag, nd, ref, c_seg * scale, std::nullopt});
                }
                if (g_seg * scale > 0.0) {
                    state.circuit.elements.push_back(core::ResistorSpec{elem_id + "_g_" + tag, nd, ref, 1.0 / (g_seg * scale)});
                }
            };

            NodeId prev = p1;
            add_shunt(prev, 0.5, "s0");
            for (std::size_t k = 0; k < nsegs; ++k) {
                const NodeId next = (k + 1u == nsegs)
                                        ? p2
                                        : state.circuit.get_or_add_node(elem_id + "_n" + std::to_string(k + 1u));
                const std::string ks = std::to_string(k);
                if (r_seg > 0.0 && l_seg > 0.0) {
                    const NodeId mid = state.circuit.get_or_add_node(elem_id + "_m" + ks);
                    state.circuit.elements.push_back(core::ResistorSpec{elem_id + "_r" + ks, prev, mid, r_seg});
                    state.circuit.elements.push_back(core::InductorSpec{elem_id + "_l" + ks, mid, next, l_seg, std::nullopt});
                } else if (r_seg > 0.0) {
                    state.circuit.elements.push_back(core::ResistorSpec{elem_id + "_r" + ks, prev, next, r_seg});
                } else if (l_seg > 0.0) {
                    state.circuit.elements.push_back(core::InductorSpec{elem_id + "_l" + ks, prev, next, l_seg, std::nullopt});
                } else {
                    state.circuit.elements.push_back(core::ResistorSpec{elem_id + "_r" + ks, prev, next, 1.0e-6});
                }
                add_shunt(next, (k + 1u == nsegs) ? 0.5 : 1.0, "s" + std::to_string(k + 1u));
                prev = next;
            }
            return Diagnostic::success();
        }
        case 'P': {
            /* Disambiguate Coupled N-conductor transmission line (CPL) vs RF Port element:
             *   CPL (ngspice standard): P<id> in1..inN ref_in out1..outN ref_out <cpl_model> [LEN=...] [NSEGS=...]
             *   CPL (compact):          P<id> in1..inN out1..outN ref <cpl_model> [LEN=...] [NSEGS=...]
             *   Port:                   P<id> p n [PORT=<k>] [Z0=<ohms>] [DC <v>] [AC <mag> [ph]] [waveform] */
            std::size_t cpl_model_idx = 0u;
            for (std::size_t ti = 4u; ti < tokens.size(); ++ti) {
                if (tokens[ti].find('=') != std::string::npos) break;
                const auto mit_check = state.models.find(to_lower(tokens[ti]));
                if (mit_check != state.models.end() && mit_check->second.kind == ModelDef::Kind::Cpl) {
                    cpl_model_idx = ti;
                    break;
                }
            }
            if (cpl_model_idx == 0u) {
                if (auto d = req_tokens(3u, "RF Port"); !d.ok()) return d;
                const NodeId np = state.resolve_node(tokens[1], scope_prefix, port_map);
                const NodeId nn = state.resolve_node(tokens[2], scope_prefix, port_map);
                double z0 = 50.0;
                std::vector<std::string> src_tokens;
                src_tokens.reserve(tokens.size());
                for (std::size_t i = 3u; i < tokens.size(); ++i) {
                    const std::size_t eq = tokens[i].find('=');
                    if (eq != std::string::npos) {
                        const std::string k = to_lower(tokens[i].substr(0, eq));
                        const std::string vstr = tokens[i].substr(eq + 1u);
                        if (k == "z0" || k == "r0" || k == "r" || k == "impedance") {
                            if (auto d = eval_value(line.line_no, vstr, params, z0); !d.ok()) return d;
                            if (z0 <= 0.0) {
                                return line_err(line.line_no, StatusCode::InvalidArgument, "RF Port Z0 must be > 0");
                            }
                            continue;
                        }
                        if (k == "port" || k == "num" || k == "portnum") {
                            continue;
                        }
                    }
                    src_tokens.push_back(tokens[i]);
                }
                double dc = 0.0;
                std::complex<double> ac{0.0, 0.0};
                std::optional<core::Waveform> wf;
                SourceParasitics sp{};
                if (!src_tokens.empty()) {
                    if (auto d = parse_independent_source_tail(
                            line.line_no, src_tokens, 0u, params, state.parse_opts.base_dir, dc, ac, wf, &sp);
                        !d.ok()) {
                        return d;
                    }
                }
                const double eff_z0 = (sp.rser_ohms > 0.0) ? sp.rser_ohms : z0;
                const NodeId vint = state.circuit.get_or_add_node(to_lower(elem_id) + "__z0");
                state.circuit.elements.push_back(core::ResistorSpec{elem_id + "__z0", np, vint, eff_z0});
                state.circuit.elements.push_back(core::VoltageSourceSpec{elem_id, vint, nn, dc, ac, std::move(wf)});
                if (scope_prefix.empty()) {
                    state.declared_ports.push_back(SpPortDecl{np, nn, eff_z0});
                }
                return Diagnostic::success();
            }

            const std::size_t n_node_toks = cpl_model_idx - 1u;
            const bool has_split_refs = (n_node_toks % 2u == 0u);
            const std::size_t n_lines = has_split_refs ? ((n_node_toks - 2u) / 2u) : ((n_node_toks - 1u) / 2u);
            if (n_lines == 0u || n_lines > 16u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "invalid CPL conductor count (expected 1..16)");
            }
            std::vector<NodeId> in_nodes(n_lines), out_nodes(n_lines);
            NodeId ref{0};
            if (has_split_refs) {
                for (std::size_t c = 0; c < n_lines; ++c) {
                    in_nodes[c] = state.resolve_node(tokens[1u + c], scope_prefix, port_map);
                    out_nodes[c] = state.resolve_node(tokens[2u + n_lines + c], scope_prefix, port_map);
                }
                ref = state.resolve_node(tokens[1u + n_lines], scope_prefix, port_map);
            } else {
                for (std::size_t c = 0; c < n_lines; ++c) {
                    in_nodes[c] = state.resolve_node(tokens[1u + c], scope_prefix, port_map);
                    out_nodes[c] = state.resolve_node(tokens[1u + n_lines + c], scope_prefix, port_map);
                }
                ref = state.resolve_node(tokens[1u + 2u * n_lines], scope_prefix, port_map);
            }

            const auto mit = state.models.find(to_lower(tokens[cpl_model_idx]));
            CplModelParams cp = mit->second.cpl_params;
            bool nsegs_explicit = cp.nsegs_explicit;
            for (std::size_t i = cpl_model_idx + 1u; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) continue;
                const std::string k = to_lower(tokens[i].substr(0, eq));
                double v = 0.0;
                if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                if (k == "len" || k == "length") cp.length_m = v;
                else if (k == "nsegs" || k == "nseg" || k == "sections") {
                    cp.nsegs = static_cast<std::size_t>(std::clamp(std::llround(v), 1LL, 128LL));
                    nsegs_explicit = true;
                }
            }

            /* Assemble N x N symmetric R, L, G, C per-unit-length matrices (either from matrix model or 2-line scalar). */
            const std::size_t nn_sz = n_lines * n_lines;
            std::vector<double> R(nn_sz, 0.0), L(nn_sz, 0.0), G(nn_sz, 0.0), C(nn_sz, 0.0);
            auto fill_mat = [&](const std::vector<double>& src, double diag_val, double off_val, bool neg_off, std::vector<double>& dst) {
                if (src.size() == nn_sz) {
                    dst = src;
                    return;
                }
                for (std::size_t i = 0; i < n_lines; ++i) {
                    dst[i * n_lines + i] = diag_val;
                    for (std::size_t j = 0; j < n_lines; ++j) {
                        if (i != j) dst[i * n_lines + j] = neg_off ? -off_val : off_val;
                    }
                }
            };
            fill_mat(cp.r_mat, cp.r_per_m, cp.rm_per_m, false, R);
            fill_mat(cp.l_mat, cp.l_per_m, cp.lm_per_m, false, L);
            fill_mat(cp.g_mat, cp.g_per_m, cp.gm_per_m, true, G);
            fill_mat(cp.c_mat, cp.c_per_m, cp.cm_per_m, true, C);

            const std::size_t nsegs = std::max<std::size_t>(1u, (!nsegs_explicit && n_lines > 2u) ? 8u : cp.nsegs);
            const double dx = cp.length_m / static_cast<double>(nsegs);

            /* Precompute per-segment shunt-to-ground and inter-line coupling C & G values. */
            std::vector<double> c_gnd_seg(n_lines, 0.0), g_gnd_seg(n_lines, 0.0);
            std::vector<double> c_mut_seg(nn_sz, 0.0), g_mut_seg(nn_sz, 0.0);
            for (std::size_t i = 0; i < n_lines; ++i) {
                double c_sum_mut = 0.0;
                double g_sum_mut = 0.0;
                for (std::size_t j = 0; j < n_lines; ++j) {
                    if (i == j) continue;
                    const double cm = (C[i * n_lines + j] < 0.0) ? -C[i * n_lines + j] : C[i * n_lines + j];
                    const double gm = (G[i * n_lines + j] < 0.0) ? -G[i * n_lines + j] : G[i * n_lines + j];
                    c_mut_seg[i * n_lines + j] = cm * dx;
                    g_mut_seg[i * n_lines + j] = gm * dx;
                    c_sum_mut += cm;
                    g_sum_mut += gm;
                }
                c_gnd_seg[i] = std::max(0.0, C[i * n_lines + i] - c_sum_mut) * dx;
                g_gnd_seg[i] = std::max(0.0, G[i * n_lines + i] - g_sum_mut) * dx;
            }

            auto add_shunt_slice = [&](const std::vector<NodeId>& slice, double scale, const std::string& tag) {
                for (std::size_t i = 0; i < n_lines; ++i) {
                    if (c_gnd_seg[i] * scale > 0.0) {
                        state.circuit.elements.push_back(core::CapacitorSpec{
                            elem_id + "_c" + std::to_string(i + 1u) + "_" + tag, slice[i], ref, c_gnd_seg[i] * scale, std::nullopt});
                    }
                    if (g_gnd_seg[i] * scale > 0.0) {
                        state.circuit.elements.push_back(core::ResistorSpec{
                            elem_id + "_g" + std::to_string(i + 1u) + "_" + tag, slice[i], ref, 1.0 / (g_gnd_seg[i] * scale)});
                    }
                    for (std::size_t j = i + 1u; j < n_lines; ++j) {
                        const double cm = c_mut_seg[i * n_lines + j] * scale;
                        const double gm = g_mut_seg[i * n_lines + j] * scale;
                        if (cm > 0.0) {
                            state.circuit.elements.push_back(core::CapacitorSpec{
                                elem_id + "_cm" + std::to_string(i + 1u) + "_" + std::to_string(j + 1u) + "_" + tag,
                                slice[i], slice[j], cm, std::nullopt});
                        }
                        if (gm > 0.0) {
                            state.circuit.elements.push_back(core::ResistorSpec{
                                elem_id + "_gm" + std::to_string(i + 1u) + "_" + std::to_string(j + 1u) + "_" + tag,
                                slice[i], slice[j], 1.0 / gm});
                        }
                    }
                }
            };

            std::vector<NodeId> prev = in_nodes;
            add_shunt_slice(prev, 0.5, "s0");
            for (std::size_t k = 0; k < nsegs; ++k) {
                const std::string ks = std::to_string(k);
                std::vector<NodeId> next(n_lines);
                std::vector<std::string> ind_ids(n_lines);
                std::vector<double> l_segs(n_lines, 0.0);
                for (std::size_t i = 0; i < n_lines; ++i) {
                    const std::string is = std::to_string(i + 1u);
                    next[i] = (k + 1u == nsegs)
                                  ? out_nodes[i]
                                  : state.circuit.get_or_add_node(elem_id + "_n" + is + "_" + std::to_string(k + 1u));
                    const double r_seg = R[i * n_lines + i] * dx;
                    const double l_seg = L[i * n_lines + i] * dx;
                    l_segs[i] = l_seg;
                    ind_ids[i] = elem_id + "_l" + is + "_" + ks;
                    if (r_seg > 0.0 && l_seg > 0.0) {
                        const NodeId mid = state.circuit.get_or_add_node(elem_id + "_m" + is + "_" + ks);
                        state.circuit.elements.push_back(core::ResistorSpec{elem_id + "_r" + is + "_" + ks, prev[i], mid, r_seg});
                        state.circuit.elements.push_back(core::InductorSpec{ind_ids[i], mid, next[i], l_seg, std::nullopt});
                    } else if (l_seg > 0.0) {
                        state.circuit.elements.push_back(core::InductorSpec{ind_ids[i], prev[i], next[i], l_seg, std::nullopt});
                    } else {
                        const double r_eff = (r_seg > 0.0) ? r_seg : 1.0e-6;
                        state.circuit.elements.push_back(core::ResistorSpec{elem_id + "_r" + is + "_" + ks, prev[i], next[i], r_eff});
                    }
                }
                for (std::size_t i = 0; i < n_lines; ++i) {
                    if (l_segs[i] <= 0.0) continue;
                    for (std::size_t j = i + 1u; j < n_lines; ++j) {
                        if (l_segs[j] <= 0.0) continue;
                        const double lm = L[i * n_lines + j];
                        if (std::abs(lm) <= 0.0) continue;
                        const double denom = std::sqrt(L[i * n_lines + i] * L[j * n_lines + j]);
                        if (denom > 0.0) {
                            const double k_mut = std::clamp(lm / denom, -0.9999, 0.9999);
                            if (std::abs(k_mut) > 1.0e-12) {
                                state.circuit.elements.push_back(core::MutualInductanceSpec{
                                    elem_id + "_k" + std::to_string(i + 1u) + "_" + std::to_string(j + 1u) + "_" + ks,
                                    ind_ids[i], ind_ids[j], k_mut});
                            }
                        }
                    }
                }
                add_shunt_slice(next, (k + 1u == nsegs) ? 0.5 : 1.0, "s" + std::to_string(k + 1u));
                prev = std::move(next);
            }
            return Diagnostic::success();
        }
        case 'U': {
            /* Xyce/PSpice digital gate primitive:
             *   U<id> <BUF|INV|NOT|AND|NAND|OR|NOR|XOR|XNOR>[(N)] <dpwr> <dgnd> <in1...> <out> <dig_model> [IO_model] [key=val...] */
            if (tokens.size() >= 7u) {
                std::string gate_low = to_lower(tokens[1]);
                const std::size_t glp = gate_low.find('(');
                if (glp != std::string::npos && gate_low.back() == ')') {
                    gate_low = gate_low.substr(0u, glp);
                }
                if (is_xyce_dig_gate_name(gate_low)) {
                    std::size_t m_idx = tokens.size();
                    while (m_idx > 5u && tokens[m_idx - 1u].find('=') != std::string::npos) {
                        --m_idx;
                    }
                    if (m_idx >= 7u) {
                        auto dmit = state.models.find(to_lower(tokens[m_idx - 1u]));
                        std::size_t model_pos = m_idx - 1u;
                        if (dmit == state.models.end() || dmit->second.kind != ModelDef::Kind::XyceDig) {
                            if (m_idx >= 8u) {
                                const auto prev_it = state.models.find(to_lower(tokens[m_idx - 2u]));
                                if (prev_it != state.models.end() && prev_it->second.kind == ModelDef::Kind::XyceDig) {
                                    dmit = prev_it;
                                    model_pos = m_idx - 2u;
                                }
                            }
                        }
                        if (dmit != state.models.end() && dmit->second.kind == ModelDef::Kind::XyceDig && model_pos >= 6u) {
                            std::vector<std::string> in_toks(tokens.begin() + 4, tokens.begin() + static_cast<std::ptrdiff_t>(model_pos - 1u));
                            return elaborate_xyce_dig_gate(
                                line.line_no, elem_id, gate_low, tokens[2], tokens[3], in_toks,
                                tokens[model_pos - 1u], dmit->second.xyce_dig_params,
                                scope_prefix, port_map, state);
                        }
                    }
                }
                if (gate_low == "jkff" || gate_low == "tff" || gate_low == "dff" ||
                    gate_low == "dltch" || gate_low == "add") {
                    std::size_t m_idx = tokens.size();
                    double ic_val = 0.0;
                    bool has_ic = false;
                    while (m_idx > 5u) {
                        const std::string& kv = tokens[m_idx - 1u];
                        const std::size_t eq = kv.find('=');
                        if (eq == std::string::npos) {
                            const std::string kl = to_lower(kv);
                            if (m_idx > 6u && (kl == "true" || kl == "false" || kl == "0" || kl == "1")) {
                                const std::string prev_low = to_lower(tokens[m_idx - 2u]);
                                if (prev_low.rfind("ic=", 0) == 0 || prev_low == "true" || prev_low == "false") {
                                    --m_idx;
                                    continue;
                                }
                            }
                            break;
                        }
                        const std::string k = to_lower(kv.substr(0, eq));
                        std::string vs = to_lower(kv.substr(eq + 1u));
                        const std::size_t comma = vs.find(',');
                        if (comma != std::string::npos) vs = vs.substr(0u, comma);
                        if (k == "ic1" || k == "ic") {
                            ic_val = (vs == "true" || vs == "1") ? 1.0 : 0.0;
                            has_ic = true;
                        } else if (k == "ic2" && !has_ic) {
                            ic_val = (vs == "true" || vs == "1") ? 0.0 : 1.0;
                            has_ic = true;
                        }
                        --m_idx;
                    }
                    const std::size_t model_pos = (m_idx > 0u) ? (m_idx - 1u) : 0u;
                    const auto dmit = (model_pos < tokens.size()) ? state.models.find(to_lower(tokens[model_pos])) : state.models.end();
                    const bool is_dig = (dmit != state.models.end() && dmit->second.kind == ModelDef::Kind::XyceDig);
                    const double v_hi = (is_dig && dmit->second.xyce_dig_params.vref_v > 0.0)
                                            ? dmit->second.xyce_dig_params.vref_v
                                            : 3.0;
                    auto inv_active_low = [&](const std::string& tag, const std::string& tok) -> NodeId {
                        const NodeId n_in = state.resolve_node(tok, scope_prefix, port_map);
                        const NodeId n_out = state.circuit.get_or_add_node(elem_id + "__" + tag);
                        const std::string v_ref = (n_in.value == 0u) ? "0" : ("v(" + state.circuit.nodes[n_in.value] + ")");
                        state.circuit.elements.push_back(core::BehavioralSourceSpec{
                            elem_id + "__" + tag + "_b", n_out, NodeId{0u}, true,
                            "0.5*(1 - tanh(20*((" + v_ref + ") - 0.5)))"});
                        return n_out;
                    };
                    if (gate_low == "add" && model_pos >= 9u && is_dig) {
                        /* U<id> ADD dpwr dgnd in1 in2 cin sum cout dmod [IC=...] */
                        const XyceDigParams& dp = dmit->second.xyce_dig_params;
                        const std::string dpwr_name = state.resolve_node_name(tokens[2], scope_prefix, port_map);
                        const std::string dgnd_name = state.resolve_node_name(tokens[3], scope_prefix, port_map);
                        const NodeId n_pwr = state.circuit.get_or_add_node(dpwr_name);
                        const NodeId n_gnd = state.circuit.get_or_add_node(dgnd_name);
                        auto nref = [&](NodeId nid) -> std::string {
                            return (nid.value == 0u) ? "0" : ("v(" + state.circuit.nodes[nid.value] + ")");
                        };
                        const std::string vp = nref(n_pwr);
                        const std::string vg = nref(n_gnd);
                        const std::string span = "max(0.1,(" + vp + "-" + vg + "))";
                        auto norm_in = [&](std::size_t idx, const std::string& tag) -> std::string {
                            const NodeId nid = state.resolve_node(tokens[idx], scope_prefix, port_map);
                            if (nid.value != n_gnd.value && dp.rload_ohms > 0.0) {
                                state.circuit.elements.push_back(core::ResistorSpec{
                                    elem_id + "_rin_" + tag, nid, n_gnd, dp.rload_ohms});
                            }
                            if (nid.value != n_gnd.value && dp.cload_f > 0.0) {
                                state.circuit.elements.push_back(core::CapacitorSpec{
                                    elem_id + "_cin_" + tag, nid, n_gnd, dp.cload_f, std::nullopt});
                            }
                            return "0.5*(1.0+tanh(10.0*(((" + nref(nid) + "-" + vg + ")/" + span + ")-0.5)))";
                        };
                        const std::string a = norm_in(4u, "a");
                        const std::string b = norm_in(5u, "b");
                        const std::string cin = norm_in(6u, "cin");
                        const std::string xab = "(" + a + "+" + b + "-2.0*" + a + "*" + b + ")";
                        const std::string sum_y = "(" + xab + "+" + cin + "-2.0*" + xab + "*" + cin + ")";
                        const std::string cout_y = "0.5*(1.0+tanh(10.0*((" + a + "*" + b + "+" + b + "*" + cin + "+" + a + "*" + cin + ")-0.5)))";
                        const double tau_s = std::max(1.0e-11, (dp.delay_s + 0.5 * (dp.s0tsw_s + dp.s1tsw_s)) / 0.6931471805599453);
                        auto drive_out = [&](std::size_t idx, const std::string& tag, const std::string& y) {
                            const NodeId n_out = state.resolve_node(tokens[idx], scope_prefix, port_map);
                            const NodeId n_drv = state.circuit.get_or_add_node(elem_id + "_" + tag + "_drv");
                            state.circuit.elements.push_back(core::BehavioralSourceSpec{
                                elem_id + "_" + tag + "_b", n_drv, NodeId{0u}, true,
                                "(" + vg + "+" + span + "*(" + y + "))"});
                            state.circuit.elements.push_back(core::ResistorSpec{
                                elem_id + "_" + tag + "_r", n_drv, n_out, 1.0});
                            state.circuit.elements.push_back(core::CapacitorSpec{
                                elem_id + "_" + tag + "_c", n_out, NodeId{0u}, tau_s, std::nullopt});
                        };
                        drive_out(7u, "sum", sum_y);
                        drive_out(8u, "cout", cout_y);
                        return Diagnostic::success();
                    }
                    if (gate_low == "jkff" && model_pos >= 11u) {
                        /* U<id> JKFF dpwr dgnd pre clr clk j k q qbar dmod [IC1=.. IC2=..] */
                        core::XspiceAnalogSpec ff{};
                        ff.id = elem_id;
                        ff.kind = core::XspiceAnalogKind::DJkff;
                        const NodeId n_j = state.resolve_node(tokens[7], scope_prefix, port_map);
                        const NodeId n_k = state.resolve_node(tokens[8], scope_prefix, port_map);
                        const NodeId n_clk = state.resolve_node(tokens[6], scope_prefix, port_map);
                        const NodeId n_set = inv_active_low("pre", tokens[4]);
                        const NodeId n_rst = inv_active_low("clr", tokens[5]);
                        const NodeId n_q = state.resolve_node(tokens[9], scope_prefix, port_map);
                        const NodeId n_qb = state.resolve_node(tokens[10], scope_prefix, port_map);
                        ff.ports = {n_j, n_k, n_clk, n_set, n_rst, n_q, n_qb};
                        ff.port_is_null = {false, false, false, false, false, false, false};
                        ff.port_group_sizes = {1, 1, 1, 1, 1, 1, 1};
                        ff.num_params["ic"] = ic_val;
                        ff.num_params["v_hi"] = v_hi;
                        state.circuit.elements.push_back(std::move(ff));
                        return Diagnostic::success();
                    }
                    if (gate_low == "tff" && model_pos >= 8u) {
                        /* U<id> TFF dpwr dgnd t clk q qbar dmod [IC1=.. IC2=..] */
                        core::XspiceAnalogSpec ff{};
                        ff.id = elem_id;
                        ff.kind = core::XspiceAnalogKind::DJkff;
                        const NodeId n_t = state.resolve_node(tokens[4], scope_prefix, port_map);
                        const NodeId n_clk = state.resolve_node(tokens[5], scope_prefix, port_map);
                        const NodeId n_q = state.resolve_node(tokens[6], scope_prefix, port_map);
                        const NodeId n_qb = state.resolve_node(tokens[7], scope_prefix, port_map);
                        ff.ports = {n_t, n_t, n_clk, NodeId{0u}, NodeId{0u}, n_q, n_qb};
                        ff.port_is_null = {false, false, false, true, true, false, false};
                        ff.port_group_sizes = {1, 1, 1, 1, 1, 1, 1};
                        ff.num_params["ic"] = ic_val;
                        ff.num_params["v_hi"] = v_hi;
                        state.circuit.elements.push_back(std::move(ff));
                        return Diagnostic::success();
                    }
                    if ((gate_low == "dff" || gate_low == "dltch") && model_pos >= 10u) {
                        /* U<id> DFF|DLTCH dpwr dgnd pre clr clk/en d q qbar dmod [IC1=.. IC2=..] */
                        core::XspiceAnalogSpec ff{};
                        ff.id = elem_id;
                        ff.kind = (gate_low == "dltch") ? core::XspiceAnalogKind::DDlatch
                                                        : core::XspiceAnalogKind::DDff;
                        const NodeId n_d = state.resolve_node(tokens[7], scope_prefix, port_map);
                        const NodeId n_clk = state.resolve_node(tokens[6], scope_prefix, port_map);
                        const NodeId n_set = inv_active_low("pre", tokens[4]);
                        const NodeId n_rst = inv_active_low("clr", tokens[5]);
                        const NodeId n_q = state.resolve_node(tokens[8], scope_prefix, port_map);
                        const NodeId n_qb = state.resolve_node(tokens[9], scope_prefix, port_map);
                        ff.ports = {n_d, n_clk, n_set, n_rst, n_q, n_qb};
                        ff.port_is_null = {false, false, false, false, false, false};
                        ff.port_group_sizes = {1, 1, 1, 1, 1, 1};
                        ff.num_params["ic"] = ic_val;
                        ff.num_params["v_hi"] = v_hi;
                        state.circuit.elements.push_back(std::move(ff));
                        return Diagnostic::success();
                    }
                }
            }
            /* Uniform Distributed RC Line (SPICE3f5 URC):
             *   U<id> n1 n2 n3 <urc_model> L=<length> [N=<lumps>] */
            if (auto d = req_tokens(6u, "Uniform distributed RC line (U)"); !d.ok()) return d;
            const auto mit = state.models.find(to_lower(tokens[4]));
            if (mit == state.models.end() || mit->second.kind != ModelDef::Kind::Urc) {
                return line_err(line.line_no, StatusCode::InvalidArgument,
                                "unresolved or non-URC .MODEL '" + tokens[4] + "'");
            }
            const UrcModelParams up = mit->second.urc_params;
            double len = 0.0;
            bool has_len = false;
            std::size_t lumps = 12u;
            for (std::size_t i = 5u; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    if (!has_len) {
                        if (auto d = eval_value(line.line_no, tokens[i], params, len); !d.ok()) return d;
                        has_len = true;
                        continue;
                    }
                    return line_err(line.line_no, StatusCode::InvalidArgument,
                                    "unexpected URC option '" + tokens[i] + "'");
                }
                const std::string k = to_lower(tokens[i].substr(0, eq));
                double v = 0.0;
                if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), params, v); !d.ok()) return d;
                if (k == "l" || k == "len" || k == "length") {
                    len = v;
                    has_len = true;
                } else if (k == "n" || k == "lumps" || k == "nsegs") {
                    lumps = static_cast<std::size_t>(std::clamp(std::llround(v), 1LL, 128LL));
                } else {
                    return line_err(line.line_no, StatusCode::InvalidArgument,
                                    "unsupported URC instance parameter '" + k + "'");
                }
            }
            if (!has_len || len <= 0.0 || up.rperl <= 0.0) {
                return line_err(line.line_no, StatusCode::InvalidArgument,
                                "URC element requires positive L and RPERL");
            }
            const NodeId n1 = state.resolve_node(tokens[1], scope_prefix, port_map);
            const NodeId n2 = state.resolve_node(tokens[2], scope_prefix, port_map);
            const NodeId nref = state.resolve_node(tokens[3], scope_prefix, port_map);
            const double r_tot = up.rperl * len;
            const double c_tot = std::max(0.0, up.cperl * len);
            const double r_seg = r_tot / static_cast<double>(lumps);
            const double c_seg = c_tot / static_cast<double>(lumps);

            auto add_urc_cap = [&](NodeId nd, double scale, const std::string& tag) {
                if (c_seg * scale > 0.0 && nd != nref) {
                    state.circuit.elements.push_back(core::CapacitorSpec{
                        elem_id + "_c_" + tag, nd, nref, c_seg * scale, std::nullopt});
                }
            };
            NodeId prev = n1;
            add_urc_cap(prev, 0.5, "0");
            for (std::size_t k = 0; k < lumps; ++k) {
                const NodeId next = (k + 1u == lumps)
                                        ? n2
                                        : state.circuit.get_or_add_node(elem_id + "_u" + std::to_string(k + 1u));
                state.circuit.elements.push_back(core::ResistorSpec{
                    elem_id + "_r" + std::to_string(k), prev, next, r_seg});
                add_urc_cap(next, (k + 1u == lumps) ? 0.5 : 1.0, std::to_string(k + 1u));
                prev = next;
            }
            return Diagnostic::success();
        }
        case 'A': {
            if (auto d = req_tokens(3u, "XSPICE A-device"); !d.ok()) return d;
            const std::string mname = to_lower(tokens.back());
            const auto mit = state.models.find(mname);
            if (mit == state.models.end() || mit->second.kind != ModelDef::Kind::Xspice) {
                return line_err(
                    line.line_no, StatusCode::Unsupported,
                    "unresolved or unsupported XSPICE .MODEL '" + tokens.back() + "' on element '" + raw_name + "'");
            }
            const auto& xp = mit->second.xspice_params;

            /* Parse scalar and [vector] port groups between instance name and model name. */
            std::vector<std::vector<std::string>> port_groups;
            bool in_vec = false;
            bool in_paren_vec = false;
            bool has_diff_vec = false;
            std::vector<std::string> cur_vec;
            for (std::size_t idx = 1u; idx + 1u < tokens.size(); ++idx) {
                std::string t = tokens[idx];
                /* Strip XSPICE port-type prefix preceding '[' (e.g. %v[, %vd[) or single-token '%vd([a b])',
                 * and handle whitespace-separated '%vd (plus minus)' / '%vd [a b]'. */
                if (!t.empty() && t.front() == '%') {
                    const std::size_t lb = t.find('[');
                    const std::size_t lp = t.find('(');
                    if (lb == std::string::npos && lp == std::string::npos) {
                        const std::string pfx = to_lower(t);
                        if (pfx == "%vd" || pfx == "%id") has_diff_vec = true;
                        if (idx + 1u < tokens.size() && !tokens[idx + 1u].empty()) {
                            const std::string& nxt = tokens[idx + 1u];
                            if (nxt.front() == '(') {
                                std::vector<std::string> grp;
                                ++idx;
                                for (; idx + 1u < tokens.size(); ++idx) {
                                    std::string pt = tokens[idx];
                                    if (!pt.empty() && pt.front() == '(') pt.erase(pt.begin());
                                    bool close_paren = false;
                                    if (!pt.empty() && pt.back() == ')') {
                                        pt.pop_back();
                                        close_paren = true;
                                    }
                                    if (!pt.empty()) {
                                        for (auto& sub : tokenize_spice_line(pt)) {
                                            grp.push_back(std::move(sub));
                                        }
                                    }
                                    if (close_paren) break;
                                }
                                if (!grp.empty()) port_groups.push_back(std::move(grp));
                                continue;
                            }
                            if (nxt.front() == '[') {
                                continue;
                            }
                        }
                        continue;
                    }
                    if (lp != std::string::npos && lb != std::string::npos && lb > lp) {
                        const std::string pfx = to_lower(t.substr(0u, lp));
                        if (pfx == "%vd" || pfx == "%id") has_diff_vec = true;
                        const std::size_t rb = t.rfind(']');
                        const std::size_t rp = t.rfind(')');
                        if (rb != std::string::npos && rp != std::string::npos && rb > lb && rp > rb) {
                            auto inner_toks = tokenize_spice_line(t.substr(lb + 1u, rb - lb - 1u));
                            if (!inner_toks.empty()) {
                                port_groups.push_back(std::move(inner_toks));
                            }
                            continue;
                        }
                        in_paren_vec = true;
                        t.erase(0u, lb);
                    } else if (lb != std::string::npos && (lp == std::string::npos || lb < lp)) {
                        const std::string pfx = to_lower(t.substr(0u, lb));
                        if (pfx == "%vd" || pfx == "%id") has_diff_vec = true;
                        t.erase(0u, lb);
                    }
                }
                if (in_paren_vec && t.size() >= 2u && t[t.size() - 2u] == ']' && t.back() == ')') {
                    t.pop_back();
                    in_paren_vec = false;
                } else if (in_paren_vec && t == ")") {
                    in_paren_vec = false;
                    continue;
                }
                if (t == "[") {
                    in_vec = true;
                    cur_vec.clear();
                    continue;
                }
                if (t == "]") {
                    if (in_vec) {
                        port_groups.push_back(std::move(cur_vec));
                        cur_vec.clear();
                        in_vec = false;
                    }
                    continue;
                }
                bool starts_vec = false;
                bool ends_vec = false;
                if (!t.empty() && t.front() == '[') {
                    starts_vec = true;
                    t.erase(t.begin());
                }
                if (!t.empty() && t.back() == ']') {
                    ends_vec = true;
                    t.pop_back();
                }
                if (starts_vec) {
                    in_vec = true;
                    cur_vec.clear();
                }
                if (in_vec) {
                    if (!t.empty()) cur_vec.push_back(std::move(t));
                    if (ends_vec) {
                        port_groups.push_back(std::move(cur_vec));
                        cur_vec.clear();
                        in_vec = false;
                    }
                } else if (!t.empty()) {
                    port_groups.push_back({std::move(t)});
                }
            }
            if (in_vec || port_groups.empty() ||
                (!xp.is_analog && xp.model_type != "d_pullup" && xp.model_type != "d_pulldown" && port_groups.size() < 2u)) {
                return line_err(
                    line.line_no, StatusCode::InvalidArgument,
                    "malformed XSPICE port list on element '" + raw_name + "'");
            }

            if (xp.is_analog) {
                core::XspiceAnalogSpec spec{};
                spec.id = elem_id;
                spec.kind = xp.analog_kind;
                spec.num_params = xp.num_params;
                spec.bool_params = xp.bool_params;
                spec.str_params = xp.str_params;
                spec.arr_params = xp.arr_params;
                if (has_diff_vec) {
                    spec.bool_params["__diff_ports"] = true;
                }

                auto append_port_tok = [&](const std::string& ptok, std::size_t& group_sz) {
                    std::string s = trim(ptok);
                    const std::string slow = to_lower(s);
                    /* Unwrap %vd(p n), %v(p), %id(p n), %i(p), %g(p) XSPICE port wrappers. */
                    if (!slow.empty() && slow[0] == '%') {
                        const std::size_t lp = s.find('(');
                        const std::size_t rp = s.rfind(')');
                        if (lp != std::string::npos && rp != std::string::npos && rp > lp) {
                            const auto inner = tokenize_spice_line(s.substr(lp + 1u, rp - lp - 1u));
                            for (const auto& nt : inner) {
                                const std::string nl = to_lower(nt);
                                if (nl == "null") {
                                    spec.ports.push_back(NodeId{0});
                                    spec.port_is_null.push_back(true);
                                } else {
                                    spec.ports.push_back(state.resolve_node(nt, scope_prefix, port_map));
                                    spec.port_is_null.push_back(false);
                                }
                                ++group_sz;
                            }
                            return;
                        }
                    }
                    if (slow == "null") {
                        spec.ports.push_back(NodeId{0});
                        spec.port_is_null.push_back(true);
                    } else {
                        spec.ports.push_back(state.resolve_node(s, scope_prefix, port_map));
                        spec.port_is_null.push_back(false);
                    }
                    ++group_sz;
                };
                for (const auto& grp : port_groups) {
                    std::size_t gsz = 0u;
                    for (const auto& ptok : grp) append_port_tok(ptok, gsz);
                    spec.port_group_sizes.push_back(gsz);
                }
                if ((spec.kind == core::XspiceAnalogKind::Table2d || spec.kind == core::XspiceAnalogKind::Table3d) &&
                    !port_groups.empty() && !port_groups.back().empty()) {
                    const std::string last_tok = to_lower(trim(port_groups.back().front()));
                    if (last_tok.rfind("%id", 0u) == 0u || last_tok.rfind("%i(", 0u) == 0u || last_tok == "%i") {
                        spec.bool_params["__out_is_current"] = true;
                    }
                }

                /* Preload inline table or Touchstone .s1p frequency-response points for XFER. */
                if (spec.kind == core::XspiceAnalogKind::Xfer) {
                    if (const auto fit = spec.str_params.find("file"); fit != spec.str_params.end()) {
                        std::filesystem::path fp(fit->second);
                        if (fp.is_relative() && !state.parse_opts.base_dir.empty()) {
                            fp = std::filesystem::path(state.parse_opts.base_dir) / fp;
                        }
                        std::ifstream ifs(fp);
                        if (!ifs) {
                            return line_err(
                                line.line_no, StatusCode::InvalidArgument,
                                "cannot open XFER file '" + fp.string() + "'");
                        }
                        double freq_scale = 1.0e9; /* Touchstone default is GHz */
                        std::string fmt = "ma";
                        std::string ln;
                        while (std::getline(ifs, ln)) {
                            const std::string tln = trim(ln);
                            if (tln.empty() || tln[0] == '!') continue;
                            if (tln[0] == '#') {
                                const auto htoks = tokenize_spice_line(tln.substr(1u));
                                for (const auto& ht : htoks) {
                                    const std::string hl = to_lower(ht);
                                    if (hl == "hz") freq_scale = 1.0;
                                    else if (hl == "khz") freq_scale = 1.0e3;
                                    else if (hl == "mhz") freq_scale = 1.0e6;
                                    else if (hl == "ghz") freq_scale = 1.0e9;
                                    else if (hl == "db" || hl == "ma" || hl == "ri") fmt = hl;
                                }
                                continue;
                            }
                            const auto rtoks = tokenize_spice_line(tln);
                            if (rtoks.size() < 3u) continue;
                            double f = 0.0, v1 = 0.0, v2 = 0.0;
                            if (!eval_value(line.line_no, rtoks[0], params, f).ok() ||
                                !eval_value(line.line_no, rtoks[1], params, v1).ok() ||
                                !eval_value(line.line_no, rtoks[2], params, v2).ok()) {
                                continue;
                            }
                            f *= freq_scale;
                            if (fmt == "ri") {
                                spec.xfer_points.push_back({f, v1, v2});
                            } else {
                                const double mag = (fmt == "db") ? std::pow(10.0, v1 / 20.0) : v1;
                                const double rad = v2 * std::numbers::pi / 180.0;
                                spec.xfer_points.push_back({f, mag * std::cos(rad), mag * std::sin(rad)});
                            }
                        }
                    } else if (const auto tit = spec.arr_params.find("table"); tit != spec.arr_params.end()) {
                        const auto& tab = tit->second;
                        const bool is_ri = spec.bool_params.count("r_i") && spec.bool_params.at("r_i");
                        const bool is_db = spec.bool_params.count("db") ? spec.bool_params.at("db") : !is_ri;
                        const bool is_rad = spec.bool_params.count("rad") && spec.bool_params.at("rad");
                        for (std::size_t ti = 0; ti + 2u < tab.size(); ti += 3u) {
                            const double f = tab[ti];
                            const double v1 = tab[ti + 1u];
                            const double v2 = tab[ti + 2u];
                            if (is_ri) {
                                spec.xfer_points.push_back({f, v1, v2});
                            } else {
                                const double mag = is_db ? std::pow(10.0, v1 / 20.0) : v1;
                                const double ang = is_rad ? v2 : (v2 * std::numbers::pi / 180.0);
                                spec.xfer_points.push_back({f, mag * std::cos(ang), mag * std::sin(ang)});
                            }
                        }
                    }
                    std::sort(spec.xfer_points.begin(), spec.xfer_points.end(),
                              [](const auto& a, const auto& b) { return a[0] < b[0]; });
                }

                /* Preload external stimulus file rows for FILESOURCE and D_SOURCE. */
                if (spec.kind == core::XspiceAnalogKind::FileSource) {
                    const auto fit = spec.str_params.find("file");
                    if (fit == spec.str_params.end() || fit->second.empty()) {
                        return line_err(line.line_no, StatusCode::InvalidArgument,
                                        "FILESOURCE requires file=\"<path>\"");
                    }
                    std::filesystem::path fp(fit->second);
                    if (fp.is_relative() && !state.parse_opts.base_dir.empty()) {
                        fp = std::filesystem::path(state.parse_opts.base_dir) / fp;
                    }
                    std::ifstream ifs(fp);
                    if (!ifs) {
                        return line_err(line.line_no, StatusCode::InvalidArgument,
                                        "cannot open FILESOURCE file '" + fp.string() + "'");
                    }
                    std::string ln;
                    while (std::getline(ifs, ln)) {
                        const std::string tln = trim(ln);
                        if (tln.empty() || tln[0] == '*' || tln[0] == '#' || tln[0] == ';') continue;
                        const auto rtoks = tokenize_spice_line(tln);
                        if (rtoks.size() < 2u) continue;
                        std::vector<double> row;
                        row.reserve(rtoks.size());
                        bool row_ok = true;
                        for (const auto& rt : rtoks) {
                            double v = 0.0;
                            if (!eval_value(line.line_no, rt, params, v).ok()) {
                                row_ok = false;
                                break;
                            }
                            row.push_back(v);
                        }
                        if (row_ok && row.size() >= 2u) {
                            spec.table_rows.push_back(std::move(row));
                        }
                    }
                } else if (spec.kind == core::XspiceAnalogKind::DSource) {
                    const auto fit = spec.str_params.find("input_file");
                    if (fit == spec.str_params.end() || fit->second.empty()) {
                        return line_err(line.line_no, StatusCode::InvalidArgument,
                                        "D_SOURCE requires input_file=\"<path>\"");
                    }
                    std::filesystem::path fp(fit->second);
                    if (fp.is_relative() && !state.parse_opts.base_dir.empty()) {
                        fp = std::filesystem::path(state.parse_opts.base_dir) / fp;
                    }
                    std::ifstream ifs(fp);
                    if (!ifs) {
                        return line_err(line.line_no, StatusCode::InvalidArgument,
                                        "cannot open D_SOURCE input_file '" + fp.string() + "'");
                    }
                    std::string ln;
                    while (std::getline(ifs, ln)) {
                        const std::string tln = trim(ln);
                        if (tln.empty() || tln[0] == '*' || tln[0] == '#' || tln[0] == ';') continue;
                        const auto rtoks = tokenize_spice_line(tln);
                        if (rtoks.size() < 2u) continue;
                        double t_val = 0.0;
                        if (!eval_value(line.line_no, rtoks[0], params, t_val).ok()) continue;
                        std::vector<double> row;
                        row.reserve(rtoks.size());
                        row.push_back(t_val);
                        for (std::size_t ri = 1u; ri < rtoks.size(); ++ri) {
                            const std::string st = to_lower(rtoks[ri]);
                            if (!st.empty() && st[0] == '1') row.push_back(1.0);
                            else if (!st.empty() && st[0] == '0') row.push_back(0.0);
                            else row.push_back(0.5);
                        }
                        spec.table_rows.push_back(std::move(row));
                    }
                } else if (spec.kind == core::XspiceAnalogKind::DState) {
                    const auto fit = spec.str_params.find("state_file");
                    if (fit == spec.str_params.end() || fit->second.empty()) {
                        return line_err(line.line_no, StatusCode::InvalidArgument,
                                        "D_STATE requires state_file=\"<path>\"");
                    }
                    std::filesystem::path fp(fit->second);
                    if (fp.is_relative() && !state.parse_opts.base_dir.empty()) {
                        fp = std::filesystem::path(state.parse_opts.base_dir) / fp;
                    }
                    std::ifstream ifs(fp);
                    if (!ifs) {
                        return line_err(line.line_no, StatusCode::InvalidArgument,
                                        "cannot open D_STATE state_file '" + fp.string() + "'");
                    }
                    std::string ln;
                    while (std::getline(ifs, ln)) {
                        const std::string tln = trim(ln);
                        if (tln.empty() || tln[0] == '*' || tln[0] == '#' || tln[0] == ';') continue;
                        spec.state_lines.push_back(tln);
                    }
                } else if (spec.kind == core::XspiceAnalogKind::DVcd) {
                    const auto fit = spec.str_params.find("file");
                    if (fit == spec.str_params.end() || fit->second.empty()) {
                        return line_err(line.line_no, StatusCode::InvalidArgument,
                                        "D_VCD requires file=\"<path>\"");
                    }
                    std::filesystem::path fp(fit->second);
                    if (fp.is_relative() && !state.parse_opts.base_dir.empty()) {
                        fp = std::filesystem::path(state.parse_opts.base_dir) / fp;
                    }
                    std::ifstream ifs(fp);
                    if (!ifs) {
                        return line_err(line.line_no, StatusCode::InvalidArgument,
                                        "cannot open D_VCD file '" + fp.string() + "'");
                    }
                    std::vector<std::string> wanted_sigs;
                    if (const auto sit = spec.str_params.find("signals"); sit != spec.str_params.end()) {
                        std::istringstream ss(sit->second);
                        std::string nm;
                        while (ss >> nm) wanted_sigs.push_back(to_lower(nm));
                    }
                    std::unordered_map<std::string, std::vector<std::size_t>> id_to_cols;
                    std::vector<std::string> scope_stack;
                    double timescale_s = 1.0e-9;
                    double cur_t = 0.0;
                    bool in_defs = true;
                    std::vector<double> cur_vals(std::max<std::size_t>(1u, wanted_sigs.size()), 0.0);
                    bool have_row = false;
                    std::string ln;
                    while (std::getline(ifs, ln)) {
                        const std::string tln = trim(ln);
                        if (tln.empty()) continue;
                        if (tln.rfind("$timescale", 0u) == 0u) {
                            std::string ts_tok = tln;
                            while (ts_tok.find("$end") == std::string::npos && std::getline(ifs, ln)) {
                                ts_tok += " " + ln;
                            }
                            const auto tst = tokenize_spice_line(ts_tok);
                            for (const auto& tok : tst) {
                                const std::string tl = to_lower(tok);
                                if (tl == "$timescale" || tl == "$end") continue;
                                double num = 1.0;
                                std::size_t pos = 0u;
                                while (pos < tl.size() && (std::isdigit(static_cast<unsigned char>(tl[pos])) || tl[pos] == '.')) ++pos;
                                if (pos > 0u) {
                                    num = std::strtod(tl.substr(0u, pos).c_str(), nullptr);
                                    const std::string u = trim(tl.substr(pos));
                                    if (u == "fs") timescale_s = num * 1.0e-15;
                                    else if (u == "ps") timescale_s = num * 1.0e-12;
                                    else if (u == "ns") timescale_s = num * 1.0e-9;
                                    else if (u == "us") timescale_s = num * 1.0e-6;
                                    else if (u == "ms") timescale_s = num * 1.0e-3;
                                    else if (u == "s") timescale_s = num;
                                }
                            }
                            continue;
                        }
                        if (in_defs) {
                            if (tln.rfind("$scope", 0u) == 0u) {
                                const auto st = tokenize_spice_line(tln);
                                if (st.size() >= 3u) scope_stack.push_back(to_lower(st[2]));
                            } else if (tln.rfind("$upscope", 0u) == 0u) {
                                if (!scope_stack.empty()) scope_stack.pop_back();
                            } else if (tln.rfind("$var", 0u) == 0u) {
                                const auto st = tokenize_spice_line(tln);
                                if (st.size() >= 5u) {
                                    const std::string vid = st[3];
                                    const std::string vname = to_lower(st[4]);
                                    std::string full;
                                    for (const auto& sc : scope_stack) full += sc + ".";
                                    full += vname;
                                    for (std::size_t ci = 0u; ci < wanted_sigs.size(); ++ci) {
                                        if (wanted_sigs[ci] == full || wanted_sigs[ci] == vname) {
                                            id_to_cols[vid].push_back(ci);
                                        }
                                    }
                                }
                            } else if (tln.rfind("$enddefinitions", 0u) == 0u) {
                                in_defs = false;
                            }
                            continue;
                        }
                        if (tln[0] == '$') continue;
                        if (tln[0] == '#') {
                            if (have_row) {
                                std::vector<double> r;
                                r.reserve(1u + cur_vals.size());
                                r.push_back(cur_t);
                                for (double cv : cur_vals) r.push_back(cv);
                                spec.table_rows.push_back(std::move(r));
                            }
                            cur_t = std::strtod(tln.c_str() + 1, nullptr) * timescale_s;
                            have_row = true;
                        } else if (tln[0] == '0' || tln[0] == '1' || tln[0] == 'x' || tln[0] == 'X' || tln[0] == 'z' || tln[0] == 'Z') {
                            const std::string vid = trim(tln.substr(1u));
                            const double bit_v = (tln[0] == '1') ? 1.0 : ((tln[0] == '0') ? 0.0 : 0.5);
                            if (auto it = id_to_cols.find(vid); it != id_to_cols.end()) {
                                for (std::size_t ci : it->second) cur_vals[ci] = bit_v;
                                have_row = true;
                            }
                        }
                    }
                    if (have_row) {
                        std::vector<double> r;
                        r.reserve(1u + cur_vals.size());
                        r.push_back(cur_t);
                        for (double cv : cur_vals) r.push_back(cv);
                        spec.table_rows.push_back(std::move(r));
                    }
                } else if (spec.kind == core::XspiceAnalogKind::Table2d || spec.kind == core::XspiceAnalogKind::Table3d) {
                    const auto fit = spec.str_params.find("file");
                    if (fit == spec.str_params.end() || fit->second.empty()) {
                        return line_err(line.line_no, StatusCode::InvalidArgument,
                                        "TABLE2D/TABLE3D requires file=\"<path>\"");
                    }
                    std::filesystem::path fp(fit->second);
                    if (fp.is_relative() && !state.parse_opts.base_dir.empty()) {
                        fp = std::filesystem::path(state.parse_opts.base_dir) / fp;
                    }
                    std::ifstream ifs(fp);
                    if (!ifs) {
                        return line_err(line.line_no, StatusCode::InvalidArgument,
                                        "cannot open TABLE2D/3D file '" + fp.string() + "'");
                    }
                    const std::size_t ndims = (spec.kind == core::XspiceAnalogKind::Table3d) ? 3u : 2u;
                    std::vector<double> nums;
                    std::vector<std::size_t> dims;
                    std::string ln;
                    std::size_t stage = 0u; /* 0 = dims, 1..ndims = axes, ndims+1 = values */
                    while (std::getline(ifs, ln)) {
                        const std::string tln = trim(ln);
                        if (tln.empty() || tln[0] == '*' || tln[0] == '#' || tln[0] == ';') continue;
                        std::istringstream ss(tln);
                        std::string tok;
                        while (ss >> tok) {
                            double val = 0.0;
                            if (!eval_value(line.line_no, tok, params, val).ok()) continue;
                            if (stage == 0u) {
                                const std::size_t sz = static_cast<std::size_t>(std::max<long long>(1LL, std::llround(val)));
                                dims.push_back(sz);
                                if (dims.size() == ndims) {
                                    spec.grid_axes.resize(ndims);
                                    stage = 1u;
                                }
                            } else if (stage <= ndims) {
                                spec.grid_axes[stage - 1u].push_back(val);
                                if (spec.grid_axes[stage - 1u].size() >= dims[stage - 1u]) {
                                    ++stage;
                                }
                            } else {
                                spec.grid_values.push_back(val);
                            }
                        }
                    }
                    (void)nums;
                }

                state.circuit.elements.push_back(std::move(spec));
                return Diagnostic::success();
            }

            auto fmt_num = [](double x) {
                std::ostringstream oss;
                oss.imbue(std::locale::classic());
                oss << std::setprecision(15) << x;
                return oss.str();
            };
            auto node_v_ref = [&](NodeId nid) -> std::string {
                if (nid.value == 0u) return "0";
                return "v(" + state.circuit.nodes[nid.value] + ")";
            };
            auto emit_buffered_b = [&](const std::string& tag, NodeId out_nd, const std::string& expr, double tau_s) {
                if (tau_s > 1.0e-15) {
                    const NodeId drv = state.circuit.get_or_add_node(elem_id + "_" + tag + "_drv");
                    state.circuit.elements.push_back(core::BehavioralSourceSpec{
                        elem_id + "_" + tag + "_b", drv, NodeId{0}, true, expr});
                    state.circuit.elements.push_back(core::ResistorSpec{
                        elem_id + "_" + tag + "_r", drv, out_nd, 1.0});
                    state.circuit.elements.push_back(core::CapacitorSpec{
                        elem_id + "_" + tag + "_c", out_nd, NodeId{0}, tau_s, std::nullopt});
                } else {
                    state.circuit.elements.push_back(core::BehavioralSourceSpec{
                        elem_id + "_" + tag + "_b", out_nd, NodeId{0}, true, expr});
                }
            };

            if (xp.model_type == "bidi_bridge" && port_groups.size() >= 2u) {
                const auto& an = port_groups[0];
                const auto& dg = port_groups[1];
                const std::size_t n = std::min(an.size(), dg.size());
                double r_taper = 20.0;
                if (auto it = xp.num_params.find("r_out"); it != xp.num_params.end() && it->second > 0.0) {
                    r_taper = it->second;
                }
                r_taper = std::max(1.0, r_taper);
                for (std::size_t bi = 0u; bi < n; ++bi) {
                    const NodeId na = state.resolve_node(an[bi], scope_prefix, port_map);
                    const NodeId nd = state.resolve_node(dg[bi], scope_prefix, port_map);
                    state.circuit.elements.push_back(
                        core::ResistorSpec{elem_id + "_bidi_" + std::to_string(bi), na, nd, r_taper});
                }
                return Diagnostic::success();
            }
            if (xp.model_type == "d_to_real" && port_groups.size() >= 2u) {
                const NodeId nin = state.resolve_node(port_groups[0][0], scope_prefix, port_map);
                const bool has_en = (port_groups.size() >= 3u && !port_groups[1].empty());
                const NodeId nout = state.resolve_node(port_groups.back()[0], scope_prefix, port_map);
                const bool has_z = (xp.num_params.find("zero") != xp.num_params.end());
                const bool has_o = (xp.num_params.find("one") != xp.num_params.end());
                if (has_z || has_o) {
                    const double v0 = has_z ? xp.num_params.at("zero") : 0.0;
                    const double v1 = has_o ? xp.num_params.at("one") : 1.0;
                    const std::string din = "0.5*(1+tanh(10*(" + node_v_ref(nin) + "-0.5)))";
                    std::string expr = fmt_num(v0) + "+(" + fmt_num(v1 - v0) + ")*" + din;
                    if (has_en) {
                        const NodeId nen = state.resolve_node(port_groups[1][0], scope_prefix, port_map);
                        const std::string en_gate = "0.5*(1+tanh(10*(" + node_v_ref(nen) + "-0.5)))";
                        expr = "(" + expr + ")*" + en_gate;
                    }
                    emit_buffered_b("d2r", nout, expr, xp.rise_delay_s);
                } else {
                    double g = 1.0;
                    double off = 0.0;
                    if (auto it = xp.num_params.find("gain"); it != xp.num_params.end() && it->second != 0.0) g = it->second;
                    if (auto it = xp.num_params.find("offset"); it != xp.num_params.end()) off = it->second;
                    const std::string expr = fmt_num(g) + "*" + node_v_ref(nin) + "+(" + fmt_num(off) + ")";
                    emit_buffered_b("d2r", nout, expr, xp.rise_delay_s);
                }
                return Diagnostic::success();
            }
            if (xp.model_type == "real_to_v" && port_groups.size() >= 2u) {
                const NodeId nin = state.resolve_node(port_groups[0][0], scope_prefix, port_map);
                const NodeId nout = state.resolve_node(port_groups[1][0], scope_prefix, port_map);
                double g = 1.0;
                double off = 0.0;
                if (auto it = xp.num_params.find("gain"); it != xp.num_params.end()) g = it->second;
                if (auto it = xp.num_params.find("offset"); it != xp.num_params.end()) off = it->second;
                const std::string expr = fmt_num(g) + "*" + node_v_ref(nin) + "+(" + fmt_num(off) + ")";
                emit_buffered_b("r2v", nout, expr, xp.rise_delay_s);
                return Diagnostic::success();
            }
            if (xp.model_type == "real_gain" && port_groups.size() >= 2u) {
                const NodeId nin = state.resolve_node(port_groups[0][0], scope_prefix, port_map);
                const NodeId nout = state.resolve_node(port_groups[1][0], scope_prefix, port_map);
                double g = 1.0;
                double in_off = 0.0;
                double out_off = 0.0;
                if (auto it = xp.num_params.find("gain"); it != xp.num_params.end()) g = it->second;
                if (auto it = xp.num_params.find("in_offset"); it != xp.num_params.end()) in_off = it->second;
                if (auto it = xp.num_params.find("out_offset"); it != xp.num_params.end()) out_off = it->second;
                /* Norton current driver into a shared 1-ohm real_summing_node so parallel real_gain/real_delay outputs sum by KCL. */
                const std::string expr = "-(" + fmt_num(g) + "*(" + node_v_ref(nin) + "+(" + fmt_num(in_off) + "))+(" + fmt_num(out_off) + "))";
                state.circuit.elements.push_back(core::BehavioralSourceSpec{
                    elem_id + "_rg_i", nout, NodeId{0u}, false, expr});
                if (nout.value != 0u) state.real_summing_nodes.insert(nout.value);
                return Diagnostic::success();
            }
            if (xp.model_type == "real_delay" && port_groups.size() >= 2u) {
                core::XspiceAnalogSpec spec{};
                spec.id = elem_id;
                spec.kind = core::XspiceAnalogKind::RealDelay;
                spec.num_params = xp.num_params;
                for (const auto& grp : port_groups) {
                    if (grp.empty()) continue;
                    const NodeId nd = state.resolve_node(grp[0], scope_prefix, port_map);
                    spec.ports.push_back(nd);
                    spec.port_group_sizes.push_back(1u);
                    spec.port_is_null.push_back(to_lower(grp[0]) == "null");
                }
                if (!spec.ports.empty() && spec.ports.back().value != 0u) {
                    state.real_summing_nodes.insert(spec.ports.back().value);
                }
                state.circuit.elements.push_back(std::move(spec));
                return Diagnostic::success();
            }
            if ((xp.model_type == "d_pullup" || xp.model_type == "d_pulldown") && !port_groups.empty() && !port_groups[0].empty()) {
                const double v_tgt = (xp.model_type == "d_pullup") ? ((xp.out_high_v != 0.0) ? xp.out_high_v : 5.0) : xp.out_low_v;
                for (std::size_t bi = 0u; bi < port_groups[0].size(); ++bi) {
                    const NodeId nd = state.resolve_node(port_groups[0][bi], scope_prefix, port_map);
                    if (xp.model_type == "d_pullup") {
                        const NodeId n_rail = state.circuit.get_or_add_node(elem_id + "_pu_rail_" + std::to_string(bi));
                        state.circuit.elements.push_back(core::VoltageSourceSpec{
                            elem_id + "_pu_v_" + std::to_string(bi), n_rail, NodeId{0u}, v_tgt, {0.0, 0.0}, std::nullopt});
                        state.circuit.elements.push_back(core::ResistorSpec{
                            elem_id + "_pu_r_" + std::to_string(bi), n_rail, nd, 1000.0});
                    } else {
                        state.circuit.elements.push_back(core::ResistorSpec{
                            elem_id + "_pd_r_" + std::to_string(bi), nd, NodeId{0u}, 1000.0});
                    }
                    if (xp.input_load_f > 0.0) {
                        state.circuit.elements.push_back(core::CapacitorSpec{
                            elem_id + "_pl_c_" + std::to_string(bi), nd, NodeId{0u}, xp.input_load_f, std::nullopt});
                    }
                }
                return Diagnostic::success();
            }

            if (xp.model_type == "adc_bridge") {
                const auto& ins = port_groups[0];
                const auto& outs = port_groups[1];
                std::vector<std::pair<NodeId, NodeId>> in_pairs;
                std::size_t idx_in = 0u;
                bool vec_diff = false;
                while (idx_in < ins.size()) {
                    const std::string s_in = trim(ins[idx_in]);
                    const std::string s_low = to_lower(s_in);
                    if (!s_low.empty() && s_low.front() == '%' && s_low.find('(') == std::string::npos) {
                        vec_diff = (s_low == "%vd" || s_low == "%id");
                        ++idx_in;
                        continue;
                    }
                    if (vec_diff) {
                        if (idx_in + 1u >= ins.size()) {
                            return line_err(line.line_no, StatusCode::InvalidArgument,
                                            "adc_bridge %vd vector requires an even number of nodes");
                        }
                        const NodeId np = state.resolve_node(s_in, scope_prefix, port_map);
                        const NodeId nn = state.resolve_node(ins[idx_in + 1u], scope_prefix, port_map);
                        in_pairs.emplace_back(np, nn);
                        idx_in += 2u;
                        continue;
                    }
                    bool parsed_inline = false;
                    if (!s_in.empty() && s_in.front() == '%') {
                        const std::size_t lp = s_in.find('(');
                        const std::size_t rp = s_in.rfind(')');
                        if (lp != std::string::npos && rp != std::string::npos && rp > lp) {
                            const auto inner = tokenize_spice_line(s_in.substr(lp + 1u, rp - lp - 1u));
                            if (inner.size() >= 2u) {
                                const NodeId np = state.resolve_node(inner[0], scope_prefix, port_map);
                                const NodeId nn = state.resolve_node(inner[1], scope_prefix, port_map);
                                in_pairs.emplace_back(np, nn);
                                parsed_inline = true;
                            } else if (inner.size() == 1u) {
                                const NodeId np = state.resolve_node(inner[0], scope_prefix, port_map);
                                in_pairs.emplace_back(np, NodeId{0u});
                                parsed_inline = true;
                            }
                        }
                    }
                    if (!parsed_inline) {
                        const NodeId nin = state.resolve_node(s_in, scope_prefix, port_map);
                        in_pairs.emplace_back(nin, NodeId{0u});
                    }
                    ++idx_in;
                }
                if (in_pairs.size() != outs.size() || in_pairs.empty()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "adc_bridge input/output width mismatch");
                }
                core::XspiceAnalogSpec spec{};
                spec.id = elem_id;
                spec.kind = core::XspiceAnalogKind::AdcBridge;
                spec.num_params["n_ch"] = static_cast<double>(in_pairs.size());
                spec.num_params["vmid"] = 0.5 * (xp.in_low_v + xp.in_high_v);
                spec.num_params["slope"] = std::max(0.05, 0.25 * std::abs(xp.in_high_v - xp.in_low_v));
                spec.ports.reserve(in_pairs.size() * 3u);
                for (std::size_t k = 0; k < in_pairs.size(); ++k) {
                    const NodeId nout = state.resolve_node(outs[k], scope_prefix, port_map);
                    spec.ports.push_back(in_pairs[k].first);
                    spec.ports.push_back(in_pairs[k].second);
                    spec.ports.push_back(nout);
                }
                state.circuit.elements.push_back(std::move(spec));
                return Diagnostic::success();
            }

            if (xp.model_type == "dac_bridge") {
                const auto& ins = port_groups[0];
                const auto& outs = port_groups[1];
                if (ins.size() != outs.size() || ins.empty()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "dac_bridge input/output width mismatch");
                }
                core::XspiceAnalogSpec spec{};
                spec.id = elem_id;
                spec.kind = core::XspiceAnalogKind::DacBridge;
                spec.num_params["n_ch"] = static_cast<double>(ins.size());
                spec.num_params["out_low"] = xp.out_low_v;
                spec.num_params["out_high"] = xp.out_high_v;
                spec.num_params["tau"] = 0.5 * (xp.t_rise_s + xp.t_fall_s) / 2.2;
                spec.ports.reserve(ins.size() * 2u);
                for (std::size_t k = 0; k < ins.size(); ++k) {
                    const NodeId nin = state.resolve_node(ins[k], scope_prefix, port_map);
                    const NodeId nout = state.resolve_node(outs[k], scope_prefix, port_map);
                    spec.ports.push_back(nin);
                    spec.ports.push_back(nout);
                }
                state.circuit.elements.push_back(std::move(spec));
                return Diagnostic::success();
            }

            /* Digital logic gates & tristate: routed to fused XspiceDigitalGateBankDevice (zero tanh B-sources). */
            if (xp.model_type == "d_tristate") {
                if (port_groups.size() < 3u || port_groups[0].empty() || port_groups[1].empty() || port_groups[2].empty()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "d_tristate requires <in> <enable> <out>");
                }
                const NodeId nin = state.resolve_node(port_groups[0][0], scope_prefix, port_map);
                const NodeId nen = state.resolve_node(port_groups[1][0], scope_prefix, port_map);
                const NodeId nout = state.resolve_node(port_groups[2][0], scope_prefix, port_map);
                core::XspiceAnalogSpec spec{};
                spec.id = elem_id;
                spec.kind = core::XspiceAnalogKind::DigitalGate;
                spec.str_params["gate_op"] = "d_tristate";
                spec.ports = {nin, nen, nout};
                spec.port_group_sizes = {1u, 1u, 1u};
                spec.port_is_null = {false, false, false};
                spec.num_params["rise_delay"] = xp.rise_delay_s;
                spec.num_params["fall_delay"] = (xp.fall_delay_s > 0.0) ? xp.fall_delay_s : xp.rise_delay_s;
                if (xp.input_load_f > 0.0) {
                    if (nin.value != 0u) {
                        state.circuit.elements.push_back(core::CapacitorSpec{
                            elem_id + "_cin0", nin, NodeId{0}, xp.input_load_f, std::nullopt});
                    }
                    if (nen.value != 0u) {
                        state.circuit.elements.push_back(core::CapacitorSpec{
                            elem_id + "_cin1", nen, NodeId{0}, xp.input_load_f, std::nullopt});
                    }
                }
                state.circuit.elements.push_back(std::move(spec));
                return Diagnostic::success();
            }
            const auto& ins = port_groups[0];
            const auto& outs = port_groups[1];
            if (ins.empty() || outs.size() != 1u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, "XSPICE digital gate requires inputs and 1 output");
            }
            core::XspiceAnalogSpec spec{};
            spec.id = elem_id;
            spec.kind = core::XspiceAnalogKind::DigitalGate;
            spec.str_params["gate_op"] = xp.model_type;
            spec.num_params["rise_delay"] = xp.rise_delay_s;
            spec.num_params["fall_delay"] = xp.fall_delay_s;
            spec.ports.reserve(ins.size() + 1u);
            spec.port_is_null.assign(ins.size() + 1u, false);
            for (std::size_t k = 0; k < ins.size(); ++k) {
                const NodeId nid = state.resolve_node(ins[k], scope_prefix, port_map);
                spec.ports.push_back(nid);
                if (xp.input_load_f > 0.0 && nid.value != 0u) {
                    state.circuit.elements.push_back(core::CapacitorSpec{
                        elem_id + "_cin" + std::to_string(k), nid, NodeId{0}, xp.input_load_f, std::nullopt});
                }
            }
            const NodeId nout = state.resolve_node(outs[0], scope_prefix, port_map);
            spec.ports.push_back(nout);
            spec.port_group_sizes = {ins.size(), 1u};
            state.circuit.elements.push_back(std::move(spec));
            return Diagnostic::success();
        }
        default:
            return line_err(line.line_no, StatusCode::Unsupported, "unsupported SPICE element '" + raw_name + "'");
    }
}

Diagnostic parse_frequency_grid(
    std::size_t line_no,
    const std::string& kind_tok,
    const std::string& n_tok,
    const std::string& fstart_tok,
    const std::string& fstop_tok,
    const ParamMap& params,
    std::vector<double>& out_freqs) {
    const std::string kind = to_lower(kind_tok);
    double n_dbl = 0.0, fstart = 0.0, fstop = 0.0;
    if (auto d = eval_value(line_no, n_tok, params, n_dbl); !d.ok()) return d;
    if (auto d = eval_value(line_no, fstart_tok, params, fstart); !d.ok()) return d;
    if (auto d = eval_value(line_no, fstop_tok, params, fstop); !d.ok()) return d;
    const auto n_pts = static_cast<std::size_t>(std::llround(n_dbl));
    if (n_pts == 0u || fstart <= 0.0 || fstop < fstart) {
        return line_err(line_no, StatusCode::InvalidArgument, "invalid frequency range or point count");
    }

    out_freqs.clear();
    if (kind == "lin") {
        if (n_pts == 1u) {
            out_freqs.push_back(fstart);
        } else {
            for (std::size_t i = 0; i < n_pts; ++i) {
                const double t = static_cast<double>(i) / static_cast<double>(n_pts - 1u);
                out_freqs.push_back(fstart + t * (fstop - fstart));
            }
        }
        return Diagnostic::success();
    }
    if (kind == "dec" || kind == "oct") {
        const double base = (kind == "dec") ? 10.0 : 2.0;
        const double span = std::log(fstop / fstart) / std::log(base);
        const std::size_t total =
            std::max<std::size_t>(1u, static_cast<std::size_t>(std::ceil(span * static_cast<double>(n_pts))));
        for (std::size_t i = 0; i <= total; ++i) {
            const double f = fstart * std::pow(base, static_cast<double>(i) / static_cast<double>(n_pts));
            if (f > fstop * (1.0 + 1.0e-12)) break;
            out_freqs.push_back(std::min(f, fstop));
        }
        if (out_freqs.empty() || out_freqs.back() < fstop * (1.0 - 1.0e-12)) {
            out_freqs.push_back(fstop);
        }
        return Diagnostic::success();
    }
    return line_err(line_no, StatusCode::InvalidArgument, "unsupported frequency sweep type '" + kind_tok + "'");
}

/* Parse v(out) or v(out_p, out_n) or bare node name into (out_p, out_n). */
Diagnostic parse_voltage_port_token(
    std::size_t line_no,
    const std::string& tok,
    const std::string& scope_prefix,
    const PortMap& port_map,
    ElaboratorState& state,
    NodeId& out_p,
    NodeId& out_n) {
    const std::string low = to_lower(tok);
    if (low.size() >= 4u && low[0] == 'v' && low[1] == '(' && low.back() == ')') {
        const std::string inner = low.substr(2u, low.size() - 3u);
        const std::size_t comma = inner.find(',');
        if (comma == std::string::npos) {
            out_p = state.resolve_node(trim(inner), scope_prefix, port_map);
            out_n = NodeId{0};
            return Diagnostic::success();
        }
        out_p = state.resolve_node(trim(inner.substr(0, comma)), scope_prefix, port_map);
        out_n = state.resolve_node(trim(inner.substr(comma + 1u)), scope_prefix, port_map);
        return Diagnostic::success();
    }
    if (!low.empty()) {
        out_p = state.resolve_node(low, scope_prefix, port_map);
        out_n = NodeId{0};
        return Diagnostic::success();
    }
    return line_err(line_no, StatusCode::InvalidArgument, "invalid output port expression '" + tok + "'");
}

/* Preprocess included file lines (does NOT swallow line 1 as a deck title). */
void preprocess_included_lines(const std::string& text, std::vector<LogicalLine>& out_lines) {
    std::istringstream iss(text);
    std::string raw;
    std::size_t line_no = 0;
    while (std::getline(iss, raw)) {
        ++line_no;
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        const std::string trimmed = trim(raw);
        if (trimmed.empty() || trimmed[0] == '*') continue;
        const std::string no_comment = trim(strip_inline_comment(trimmed));
        if (no_comment.empty()) continue;
        if (no_comment[0] == '+' && !out_lines.empty()) {
            out_lines.back().text.push_back(' ');
            out_lines.back().text += trim(no_comment.substr(1u));
        } else {
            out_lines.push_back(LogicalLine{line_no, no_comment});
        }
    }
}

Diagnostic load_include_file(
    std::size_t line_no,
    const std::string& raw_path,
    const std::optional<std::string>& lib_section,
    const std::string& scope_prefix,
    const PortMap& port_map,
    ParamMap& local_params,
    ElaboratorState& state,
    SplicedPass1Collector& collector) {
    namespace fs = std::filesystem;
    std::string clean_raw = unquote(raw_path);
    std::replace(clean_raw.begin(), clean_raw.end(), '\\', '/');
    fs::path rel_p = clean_raw;
    fs::path p = rel_p;
    if (p.is_relative() && !state.parse_opts.base_dir.empty()) {
        p = fs::path(state.parse_opts.base_dir) / p;
    }
    const std::string norm = p.lexically_normal().string();
    if (state.include_stack.size() >= state.parse_opts.max_include_depth) {
        return line_err(line_no, StatusCode::ResourceExhausted, ".INCLUDE/.LIB nesting depth exceeded");
    }
    const std::string stack_key =
        lib_section.has_value() ? (norm + "#" + to_lower(*lib_section)) : norm;
    if (std::find(state.include_stack.begin(), state.include_stack.end(), stack_key) != state.include_stack.end()) {
        return line_err(line_no, StatusCode::InvalidArgument, "cyclic .INCLUDE/.LIB of '" + norm + "'");
    }
    std::ifstream ifs(p);
    if (!ifs) {
        /* Fallback: segment-by-segment case-insensitive path lookup (Windows-authored netlists on Linux). */
        std::error_code ec;
        fs::path cur;
        fs::path rem;
        if (rel_p.is_relative() && !state.parse_opts.base_dir.empty() && fs::is_directory(state.parse_opts.base_dir, ec)) {
            cur = fs::path(state.parse_opts.base_dir);
            rem = rel_p.lexically_normal();
        } else if (p.has_parent_path() && fs::is_directory(p.parent_path(), ec)) {
            cur = p.parent_path();
            rem = p.filename();
        }
        if (!cur.empty() && !rem.empty()) {
            bool matched = true;
            for (const auto& part : rem) {
                const std::string ps = part.string();
                if (ps.empty() || ps == ".") continue;
                if (ps == "..") {
                    cur = cur.parent_path();
                    continue;
                }
                fs::path exact = cur / part;
                if (fs::exists(exact, ec)) {
                    cur = exact;
                    continue;
                }
                const std::string want_low = to_lower(ps);
                bool found_seg = false;
                if (fs::is_directory(cur, ec)) {
                    for (const auto& ent : fs::directory_iterator(cur, ec)) {
                        if (to_lower(ent.path().filename().string()) == want_low) {
                            cur = ent.path();
                            found_seg = true;
                            break;
                        }
                    }
                }
                if (!found_seg) {
                    matched = false;
                    break;
                }
            }
            if (matched && fs::is_regular_file(cur, ec)) {
                ifs.open(cur);
            }
        }
    }
    if (!ifs) {
        return line_err(line_no, StatusCode::InvalidArgument, "cannot open .INCLUDE/.LIB file '" + norm + "'");
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    std::vector<LogicalLine> inc_lines;
    preprocess_included_lines(oss.str(), inc_lines);

    if (lib_section.has_value()) {
        const std::string want = to_lower(*lib_section);
        std::vector<LogicalLine> sec_lines;
        bool in_sec = false;
        bool found = false;
        for (const auto& l : inc_lines) {
            const auto toks = tokenize_spice_line(l.text);
            if (!toks.empty() && to_lower(toks[0]) == ".lib" && toks.size() == 2u) {
                if (to_lower(toks[1]) == want) {
                    in_sec = true;
                    found = true;
                }
                continue;
            }
            if (!toks.empty() && to_lower(toks[0]) == ".endl") {
                if (in_sec) in_sec = false;
                continue;
            }
            if (in_sec) sec_lines.push_back(l);
        }
        if (!found) {
            return line_err(line_no, StatusCode::InvalidArgument,
                            ".LIB section '" + *lib_section + "' not found in '" + norm + "'");
        }
        inc_lines = std::move(sec_lines);
    }

    const std::string inc_base = p.parent_path().string();
    for (auto& l : inc_lines) {
        l.base_dir = inc_base;
    }

    const std::string prev_base = state.parse_opts.base_dir;
    state.parse_opts.base_dir = inc_base;
    state.include_stack.push_back(stack_key);
    const auto d = elaborate_lines(inc_lines, scope_prefix, port_map, local_params, state, &collector);
    state.include_stack.pop_back();
    state.parse_opts.base_dir = prev_base;
    return d;
}

struct IfFrame {
    bool parent_active{true};
    bool branch_taken{false};
    bool cur_active{false};
    bool saw_else{false};
};

Diagnostic parse_func_directive(
    std::size_t line_no,
    const std::string& raw_line,
    UserFuncMap& user_funcs) {
    /* Syntax: .FUNC name(a, b, ...) {expr}  OR  .FUNC name(a, b, ...) = expr */
    std::string rest = trim(raw_line);
    /* Strip leading .func */
    std::size_t sp = 0;
    while (sp < rest.size() && !std::isspace(static_cast<unsigned char>(rest[sp]))) ++sp;
    rest = trim(rest.substr(sp));
    const std::size_t lp = rest.find('(');
    const std::size_t rp = (lp != std::string::npos) ? rest.find(')', lp + 1u) : std::string::npos;
    if (lp == std::string::npos || rp == std::string::npos || lp == 0u) {
        return line_err(line_no, StatusCode::InvalidArgument, ".FUNC requires name(arg1, ...) {expr}");
    }
    const std::string fn_name = to_lower(trim(rest.substr(0, lp)));
    const std::string arg_str = rest.substr(lp + 1u, rp - lp - 1u);
    std::string body = trim(rest.substr(rp + 1u));
    if (!body.empty() && body[0] == '=') body = trim(body.substr(1u));
    while (body.size() >= 2u &&
           ((body.front() == '{' && body.back() == '}') ||
            (body.front() == '\'' && body.back() == '\''))) {
        body = trim(body.substr(1u, body.size() - 2u));
    }
    if (fn_name.empty() || body.empty()) {
        return line_err(line_no, StatusCode::InvalidArgument, ".FUNC requires non-empty name and body");
    }
    UserFuncDef def{};
    def.body = body;
    std::istringstream aiss(arg_str);
    std::string arg;
    while (std::getline(aiss, arg, ',')) {
        const std::string a_low = to_lower(trim(arg));
        if (!a_low.empty()) def.params.push_back(a_low);
    }
    user_funcs[fn_name] = std::move(def);
    return Diagnostic::success();
}

Diagnostic elaborate_lines(
    const std::vector<LogicalLine>& lines,
    const std::string& scope_prefix,
    const PortMap& port_map,
    ParamMap& local_params,
    ElaboratorState& state,
    SplicedPass1Collector* splice_out) {
    /* First pass in scope: process .IF/.ELSEIF/.ELSE/.ENDIF, .FUNC, .INCLUDE, .LIB, .GLOBAL, .PARAM, .OSDI, .MODEL, and .SUBCKT. */
    std::vector<LogicalLine> local_remaining;
    std::vector<LogicalLine> local_deferred_params;
    std::vector<LogicalLine> local_deferred_models;
    auto& remaining = (splice_out != nullptr) ? *splice_out->remaining : local_remaining;
    auto& deferred_params = (splice_out != nullptr) ? *splice_out->deferred_params : local_deferred_params;
    auto& deferred_models = (splice_out != nullptr) ? *splice_out->deferred_models : local_deferred_models;
    if (splice_out == nullptr) {
        remaining.reserve(lines.size());
    }
    SplicedPass1Collector pass_collector{&remaining, &deferred_params, &deferred_models};
    std::vector<IfFrame> if_stack;

    std::unordered_set<std::string> locked_overrides;
    if (scope_prefix.empty()) {
        for (const auto& [ok, ov] : state.parse_opts.param_overrides) {
            const std::string key = to_lower(ok);
            locked_overrides.insert(key);
            local_params[key] = ov;
            state.global_params[key] = ov;
        }
    }
    const std::unordered_set<std::string>* locked_ptr =
        (scope_prefix.empty() && !locked_overrides.empty()) ? &locked_overrides : nullptr;

    auto is_active = [&]() -> bool {
        return if_stack.empty() || if_stack.back().cur_active;
    };

    for (std::size_t idx = 0; idx < lines.size(); ++idx) {
        const auto& line = lines[idx];
        const auto tokens = tokenize_spice_line(line.text);
        if (tokens.empty()) continue;

        if (tokens[0][0] == '.') {
            const std::string cmd = to_lower(tokens[0]);
            const bool is_if = (cmd == ".if" || cmd.rfind(".if(", 0) == 0);
            const bool is_elseif = (cmd == ".elseif" || cmd == ".elif" ||
                                    cmd.rfind(".elseif(", 0) == 0 || cmd.rfind(".elif(", 0) == 0);
            if (is_if) {
                const bool parent_on = is_active();
                IfFrame fr{};
                fr.parent_active = parent_on;
                if (parent_on) {
                    const std::size_t cond_pos = 3u;
                    std::string expr = trim(line.text.substr(cond_pos));
                    double cond = 0.0;
                    if (auto d = eval_value(line.line_no, expr, local_params, cond); !d.ok()) return d;
                    fr.cur_active = (cond != 0.0);
                    fr.branch_taken = fr.cur_active;
                }
                if_stack.push_back(fr);
                continue;
            }
            if (is_elseif) {
                if (if_stack.empty() || if_stack.back().saw_else) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "unexpected .ELSEIF without open .IF");
                }
                auto& fr = if_stack.back();
                if (!fr.parent_active || fr.branch_taken) {
                    fr.cur_active = false;
                } else {
                    const std::size_t cond_pos =
                        (cmd.rfind(".elseif", 0) == 0) ? 7u : 5u;
                    std::string expr = trim(line.text.substr(cond_pos));
                    double cond = 0.0;
                    if (auto d = eval_value(line.line_no, expr, local_params, cond); !d.ok()) return d;
                    fr.cur_active = (cond != 0.0);
                    if (fr.cur_active) fr.branch_taken = true;
                }
                continue;
            }
            if (cmd == ".else") {
                if (if_stack.empty() || if_stack.back().saw_else) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "unexpected .ELSE without open .IF");
                }
                auto& fr = if_stack.back();
                fr.saw_else = true;
                fr.cur_active = fr.parent_active && !fr.branch_taken;
                if (fr.cur_active) fr.branch_taken = true;
                continue;
            }
            if (cmd == ".endif") {
                if (if_stack.empty()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "unexpected .ENDIF without matching .IF");
                }
                if_stack.pop_back();
                continue;
            }
            if (!is_active()) continue;

            if (cmd == ".end") break;
            if (cmd == ".func") {
                if (auto d = parse_func_directive(line.line_no, line.text, state.user_funcs); !d.ok()) return d;
                continue;
            }
            if (cmd == ".include" || cmd == ".inc" || cmd == ".incl") {
                if (tokens.size() < 2u) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".INCLUDE requires file path");
                }
                if (auto d = load_include_file(line.line_no, tokens[1], std::nullopt, scope_prefix, port_map, local_params, state, pass_collector);
                    !d.ok()) {
                    return d;
                }
                continue;
            }
            if (cmd == ".lib") {
                if (tokens.size() < 2u) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".LIB requires file path [section]");
                }
                const std::optional<std::string> sec = (tokens.size() >= 3u) ? std::optional<std::string>{tokens[2]} : std::nullopt;
                if (auto d = load_include_file(line.line_no, tokens[1], sec, scope_prefix, port_map, local_params, state, pass_collector);
                    !d.ok()) {
                    return d;
                }
                continue;
            }
            if (cmd == ".global") {
                for (std::size_t i = 1u; i < tokens.size(); ++i) {
                    state.global_nodes.insert(to_lower(tokens[i]));
                }
                continue;
            }
            if (cmd == ".param" || cmd == ".csparam" || cmd == ".global_param") {
                if (auto d = parse_param_assignments(line.line_no, tokens, 1u, local_params, locked_ptr); !d.ok()) {
                    deferred_params.push_back(line);
                    continue;
                }
                if (scope_prefix.empty()) {
                    for (const auto& [k, v] : local_params) state.global_params[k] = v;
                }
                continue;
            }
            if (cmd == ".control") {
                /* Scan ngspice/IHP SG13G2 .control ... .endc block for `pre_osdi <path>` directives
                 * and preserve top-level script lines for fallback let/$&var/tran extraction when no
                 * dot-analysis cards are present. */
                for (++idx; idx < lines.size(); ++idx) {
                    const auto ctoks = tokenize_spice_line(lines[idx].text);
                    if (ctoks.empty()) continue;
                    const std::string c0 = to_lower(ctoks[0]);
                    if (c0 == ".endc") break;
                    if (c0 == "pre_osdi" && ctoks.size() >= 2u) {
                        state.registered_osdi_libs.push_back(state.resolve_osdi_path(unquote(ctoks[1])));
                    } else if (scope_prefix.empty()) {
                        state.raw_control_script_lines.push_back(lines[idx]);
                    }
                }
                continue;
            }
            if ((cmd == ".option" || cmd == ".options") && scope_prefix.empty()) {
                /* Pass-1 pre-scan of .OPTION SCALE / TNOM / TEMP / DEFW / DEFL so geometry defaults
                 * apply before device elaboration regardless of directive order. */
                for (std::size_t i = 1u; i < tokens.size(); ++i) {
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) continue;
                    const std::string k = to_lower(tokens[i].substr(0, eq));
                    double v = 0.0;
                    if (!eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, v).ok()) continue;
                    if (k == "scale" && v > 0.0) {
                        state.options.scale = v;
                    } else if (k == "tnom") {
                        state.options.tnom_c = v;
                    } else if (k == "defw" && v > 0.0) {
                        state.options.defw = v;
                    } else if (k == "defl" && v > 0.0) {
                        state.options.defl = v;
                    } else if (k == "temp" && !state.parse_opts.temp_override_c.has_value()) {
                        state.options.temperature_c = v;
                        local_params["temp"] = v;
                        local_params["temper"] = v;
                        state.global_params["temp"] = v;
                        state.global_params["temper"] = v;
                    }
                }
            }
            if (cmd == ".temp" && scope_prefix.empty() && !state.parse_opts.temp_override_c.has_value() && tokens.size() >= 2u) {
                double t0 = state.options.temperature_c;
                if (eval_value(line.line_no, tokens[1], local_params, t0).ok()) {
                    state.options.temperature_c = t0;
                    local_params["temp"] = t0;
                    local_params["temper"] = t0;
                    state.global_params["temp"] = t0;
                    state.global_params["temper"] = t0;
                }
            }
            if (cmd == ".osdi") {
                if (tokens.size() < 2u) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".OSDI requires library path");
                }
                state.registered_osdi_libs.push_back(state.resolve_osdi_path(unquote(tokens[1])));
                continue;
            }
            if (cmd == ".va" || cmd == ".hdl" || cmd == ".verilog") {
                if (tokens.size() < 2u) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, cmd + " requires Verilog-A/AMS/Verilog file path");
                }
                const std::string resolved = state.resolve_osdi_path(unquote(tokens[1]));
                std::string explicit_mod;
                for (std::size_t i = 2u; i < tokens.size(); ++i) {
                    const std::size_t eq = tokens[i].find('=');
                    if (eq != std::string::npos && to_lower(tokens[i].substr(0, eq)) == "module") {
                        explicit_mod = unquote(tokens[i].substr(eq + 1u));
                    } else if (eq == std::string::npos && explicit_mod.empty()) {
                        explicit_mod = unquote(tokens[i]);
                    }
                }
                if (!explicit_mod.empty()) {
                    state.vams_modules[to_lower(explicit_mod)] = {resolved, explicit_mod};
                }
                {
                    std::ifstream ifs(resolved);
                    if (!ifs) {
                        if (explicit_mod.empty()) {
                            return line_err(line.line_no, StatusCode::InvalidArgument,
                                            "failed to open VAMS file '" + resolved + "'");
                        }
                    } else {
                        std::ostringstream oss;
                        oss << ifs.rdbuf();
                        const std::string raw = oss.str();
                        std::string clean;
                        clean.reserve(raw.size());
                        for (std::size_t i = 0u; i < raw.size(); ++i) {
                            if (raw[i] == '/' && i + 1u < raw.size() && raw[i + 1u] == '/') {
                                while (i < raw.size() && raw[i] != '\n') ++i;
                                clean.push_back('\n');
                            } else if (raw[i] == '/' && i + 1u < raw.size() && raw[i + 1u] == '*') {
                                i += 2u;
                                while (i + 1u < raw.size() && !(raw[i] == '*' && raw[i + 1u] == '/')) ++i;
                                ++i;
                            } else {
                                clean.push_back(raw[i]);
                            }
                        }
                        std::size_t p = 0u;
                        bool found_any = !explicit_mod.empty();
                        while (p < clean.size()) {
                            while (p < clean.size() && !(std::isalpha(static_cast<unsigned char>(clean[p])) || clean[p] == '_')) ++p;
                            const std::size_t s = p;
                            while (p < clean.size() && (std::isalnum(static_cast<unsigned char>(clean[p])) || clean[p] == '_')) ++p;
                            if (p > s && to_lower(clean.substr(s, p - s)) == "module") {
                                while (p < clean.size() && std::isspace(static_cast<unsigned char>(clean[p]))) ++p;
                                const std::size_t ms = p;
                                while (p < clean.size() && (std::isalnum(static_cast<unsigned char>(clean[p])) || clean[p] == '_')) ++p;
                                if (p > ms) {
                                    const std::string mname = clean.substr(ms, p - ms);
                                    state.vams_modules[to_lower(mname)] = {resolved, mname};
                                    found_any = true;
                                }
                            }
                        }
                        if (!found_any) {
                            return line_err(line.line_no, StatusCode::InvalidArgument,
                                            "no module found in VAMS file '" + resolved + "'");
                        }
                    }
                }
                continue;
            }
            if (cmd == ".vec") {
                if (tokens.size() < 2u) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".VEC requires a vector file path");
                }
                const std::string raw_vec = unquote(tokens[1]);
                std::string resolved = state.resolve_osdi_path(raw_vec);
                std::ifstream ifs(resolved);
                if (!ifs && !line.base_dir.empty()) {
                    const std::filesystem::path alt = std::filesystem::path(line.base_dir) / raw_vec;
                    ifs.open(alt);
                    if (ifs) resolved = alt.string();
                }
                if (!ifs) {
                    return line_err(line.line_no, StatusCode::InvalidArgument,
                                    "failed to open .VEC file '" + raw_vec + "'");
                }
                std::vector<int> radix;
                std::vector<char> io_col;
                std::vector<std::string> vnames;
                double tunit_s = 1.0e-9;
                double vih = 1.8;
                double vil = 0.0;
                double trise_u = 1.0;
                double tfall_u = 1.0;
                struct VecRow {
                    double time_s{0.0};
                    std::vector<std::string> cols;
                };
                std::vector<VecRow> rows;
                auto expand_vname = [&](const std::string& tok) {
                    const std::size_t lb = tok.find_first_of("[<");
                    const std::size_t rb = (lb != std::string::npos) ? tok.find_first_of("]>", lb) : std::string::npos;
                    if (lb != std::string::npos && rb != std::string::npos && rb > lb + 1u) {
                        const std::string base = tok.substr(0u, lb);
                        const std::string rng = tok.substr(lb + 1u, rb - lb - 1u);
                        const std::size_t col = rng.find(':');
                        if (col != std::string::npos) {
                            const int a = std::stoi(rng.substr(0u, col));
                            const int b = std::stoi(rng.substr(col + 1u));
                            const int step = (a >= b) ? -1 : 1;
                            for (int idx = a;; idx += step) {
                                vnames.push_back(base + std::to_string(idx));
                                if (idx == b) break;
                            }
                            return;
                        }
                    }
                    vnames.push_back(tok);
                };
                std::string raw_line;
                while (std::getline(ifs, raw_line)) {
                    const std::size_t sc = raw_line.find(';');
                    if (sc != std::string::npos) raw_line.resize(sc);
                    const std::string trimmed = trim(raw_line);
                    if (trimmed.empty()) continue;
                    const auto vtoks = tokenize_spice_line(trimmed);
                    if (vtoks.empty()) continue;
                    const std::string kw = to_lower(vtoks[0]);
                    if (kw == "radix") {
                        radix.clear();
                        for (std::size_t i = 1u; i < vtoks.size(); ++i) {
                            const std::string& rt = vtoks[i];
                            for (char ch : rt) {
                                if (ch >= '1' && ch <= '4') radix.push_back(ch - '0');
                            }
                        }
                    } else if (kw == "io") {
                        io_col.clear();
                        for (std::size_t i = 1u; i < vtoks.size(); ++i) {
                            for (char ch : vtoks[i]) {
                                const char lc = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                                if (lc == 'i' || lc == 'o' || lc == 'b' || lc == 'u') io_col.push_back(lc);
                            }
                        }
                    } else if (kw == "vname") {
                        vnames.clear();
                        for (std::size_t i = 1u; i < vtoks.size(); ++i) expand_vname(vtoks[i]);
                    } else if (kw == "tunit" && vtoks.size() >= 2u) {
                        const std::string u = to_lower(vtoks[1]);
                        if (u == "fs") tunit_s = 1.0e-15;
                        else if (u == "ps") tunit_s = 1.0e-12;
                        else if (u == "ns") tunit_s = 1.0e-9;
                        else if (u == "us") tunit_s = 1.0e-6;
                        else if (u == "ms") tunit_s = 1.0e-3;
                        else if (u == "s") tunit_s = 1.0;
                    } else if (kw == "vih" && vtoks.size() >= 2u) {
                        (void)eval_value(line.line_no, vtoks[1], local_params, vih);
                    } else if (kw == "vil" && vtoks.size() >= 2u) {
                        (void)eval_value(line.line_no, vtoks[1], local_params, vil);
                    } else if (kw == "trise" && vtoks.size() >= 2u) {
                        (void)eval_value(line.line_no, vtoks[1], local_params, trise_u);
                    } else if (kw == "tfall" && vtoks.size() >= 2u) {
                        (void)eval_value(line.line_no, vtoks[1], local_params, tfall_u);
                    } else if (kw == "voh" || kw == "vol" || kw == "odelay" || kw == "tdelay" ||
                               kw == "slope" || kw == "period" || kw == "chkwindow" || kw == "tcheck" ||
                               kw == "enable" || kw == "mask" || kw == "vref" || kw == "vth") {
                        continue;
                    } else {
                        char* endp = nullptr;
                        const double tv = std::strtod(vtoks[0].c_str(), &endp);
                        if (endp != vtoks[0].c_str() && *endp == '\0' && std::isfinite(tv) && vtoks.size() >= 2u) {
                            VecRow vr{};
                            vr.time_s = tv * tunit_s;
                            vr.cols.assign(vtoks.begin() + 1, vtoks.end());
                            rows.push_back(std::move(vr));
                        }
                    }
                }
                const double trise_s = std::max(1.0e-12, trise_u * tunit_s);
                const double tfall_s = std::max(1.0e-12, tfall_u * tunit_s);
                std::size_t bit_off = 0u;
                for (std::size_t ci = 0u; ci < radix.size(); ++ci) {
                    const auto width = static_cast<std::size_t>(radix[ci]);
                    const char dir = (ci < io_col.size()) ? io_col[ci] : 'i';
                    if (dir == 'i' || dir == 'b') {
                        for (std::size_t bi = 0u; bi < width && (bit_off + bi) < vnames.size(); ++bi) {
                            const std::string& sig_name = vnames[bit_off + bi];
                            const unsigned shift = static_cast<unsigned>(width - 1u - bi);
                            core::PwlWaveform pwl{};
                            int prev_bit = -1;
                            for (const auto& vr : rows) {
                                if (ci >= vr.cols.size() || vr.cols[ci].empty()) continue;
                                const char ch = vr.cols[ci][0];
                                int dig = -1;
                                if (ch >= '0' && ch <= '9') dig = ch - '0';
                                else if (ch >= 'a' && ch <= 'f') dig = 10 + (ch - 'a');
                                else if (ch >= 'A' && ch <= 'F') dig = 10 + (ch - 'A');
                                if (dig < 0) continue; /* Hold previous on X/Z. */
                                const int bit = (dig >> shift) & 1;
                                const double v_new = (bit != 0) ? vih : vil;
                                if (prev_bit < 0) {
                                    pwl.points.push_back(core::PwlPoint{vr.time_s, v_new});
                                    prev_bit = bit;
                                } else if (bit != prev_bit) {
                                    const double v_old = (prev_bit != 0) ? vih : vil;
                                    const double tramp = (bit != 0) ? trise_s : tfall_s;
                                    if (!pwl.points.empty() && vr.time_s > pwl.points.back().time_s) {
                                        pwl.points.push_back(core::PwlPoint{vr.time_s, v_old});
                                    }
                                    const double t_end = vr.time_s + tramp;
                                    if (pwl.points.empty() || t_end > pwl.points.back().time_s) {
                                        pwl.points.push_back(core::PwlPoint{t_end, v_new});
                                    }
                                    prev_bit = bit;
                                }
                            }
                            if (!pwl.points.empty()) {
                                const NodeId nid = state.resolve_node(sig_name, scope_prefix, port_map);
                                const double dc0 = pwl.points.front().value;
                                state.circuit.elements.push_back(core::VoltageSourceSpec{
                                    "V__vec_" + to_lower(sig_name), nid, NodeId{0u}, dc0, {0.0, 0.0},
                                    core::Waveform{std::move(pwl)}});
                            }
                        }
                    }
                    bit_off += width;
                }
                continue;
            }
            if (cmd == ".model") {
                deferred_models.push_back(line);
                continue;
            }
            if (cmd == ".subckt") {
                if (tokens.size() < 2u) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".SUBCKT requires a subcircuit name");
                }
                SubcktDef def{};
                def.name = to_lower(tokens[1]);
                def.base_dir = state.parse_opts.base_dir;
                bool in_params = false;
                bool in_optional = false;
                for (std::size_t i = 2u; i < tokens.size(); ++i) {
                    const std::string tlow = to_lower(tokens[i]);
                    if (tlow == "params:") {
                        in_params = true;
                        in_optional = false;
                        continue;
                    }
                    if (tlow == "optional:") {
                        in_optional = true;
                        in_params = false;
                        continue;
                    }
                    const std::size_t eq = tokens[i].find('=');
                    if (in_optional) {
                        if (eq != std::string::npos) {
                            def.optional_ports.emplace_back(
                                to_lower(tokens[i].substr(0, eq)), tokens[i].substr(eq + 1u));
                        } else {
                            def.optional_ports.emplace_back(tlow, "0");
                        }
                    } else if (in_params || eq != std::string::npos) {
                        if (eq == std::string::npos) {
                            return line_err(line.line_no, StatusCode::InvalidArgument, "expected k=v in .SUBCKT PARAMS:");
                        }
                        def.default_params.emplace_back(to_lower(tokens[i].substr(0, eq)), tokens[i].substr(eq + 1u));
                    } else {
                        def.ports.push_back(tlow);
                    }
                }
                bool found_ends = false;
                int depth = 1;
                while (++idx < lines.size()) {
                    const auto body_toks = tokenize_spice_line(lines[idx].text);
                    if (!body_toks.empty()) {
                        const std::string bcmd = to_lower(body_toks[0]);
                        if (bcmd == ".subckt") ++depth;
                        else if (bcmd == ".ends") {
                            --depth;
                            if (depth == 0) {
                                found_ends = true;
                                break;
                            }
                        }
                    }
                    def.body.push_back(lines[idx]);
                }
                if (!found_ends) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, "unterminated .SUBCKT '" + def.name + "' (missing .ENDS)");
                }
                state.subckts[def.name] = std::move(def);
                continue;
            }
            if (cmd == ".data") {
                if (!scope_prefix.empty()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".DATA is only allowed at top level");
                }
                if (tokens.size() < 3u) {
                    return line_err(line.line_no, StatusCode::InvalidArgument,
                                    ".DATA requires <name> <p1> [p2 ...] or <name> [MER] FILE='<path>'");
                }
                DataTableSpec dt{};
                dt.name = to_lower(tokens[1]);

                std::string data_file;
                std::vector<std::string> raw_data_toks;
                for (std::size_t ti = 2u; ti < tokens.size(); ++ti) {
                    const std::string tlow = to_lower(tokens[ti]);
                    if (tlow.rfind("file=", 0) == 0) {
                        data_file = unquote(tokens[ti].substr(5u));
                    } else if (tlow == "file" && ti + 1u < tokens.size()) {
                        data_file = unquote(tokens[++ti]);
                    } else if (tlow == "mer" || tlow == "lam") {
                        /* HSPICE merge/lambda table qualifier */
                    } else {
                        raw_data_toks.push_back(tokens[ti]);
                    }
                }

                if (!data_file.empty()) {
                    std::filesystem::path fpath(data_file);
                    if (fpath.is_relative() && !state.parse_opts.base_dir.empty()) {
                        fpath = std::filesystem::path(state.parse_opts.base_dir) / fpath;
                    }
                    std::ifstream ifs(fpath);
                    if (!ifs) {
                        return line_err(line.line_no, StatusCode::InvalidArgument,
                                        "cannot open .DATA FILE '" + fpath.string() + "'");
                    }
                    std::string fline;
                    while (std::getline(ifs, fline)) {
                        const std::string t = trim(fline);
                        if (t.empty() || t[0] == '*' || t[0] == '#' || t[0] == ';') continue;
                        const auto ftoks = tokenize_spice_line(t);
                        raw_data_toks.insert(raw_data_toks.end(), ftoks.begin(), ftoks.end());
                    }
                } else {
                    /* Consume subsequent data rows until .ENDDATA (if present). */
                    std::size_t look = idx + 1u;
                    bool has_enddata = false;
                    for (std::size_t k = look; k < lines.size(); ++k) {
                        const auto ltoks = tokenize_spice_line(lines[k].text);
                        if (!ltoks.empty() && to_lower(ltoks[0]) == ".enddata") {
                            has_enddata = true;
                            break;
                        }
                        if (!ltoks.empty() && ltoks[0][0] == '.') {
                            break;
                        }
                    }
                    if (has_enddata) {
                        while (++idx < lines.size()) {
                            const auto rtoks = tokenize_spice_line(lines[idx].text);
                            if (rtoks.empty()) continue;
                            if (to_lower(rtoks[0]) == ".enddata") break;
                            raw_data_toks.insert(raw_data_toks.end(), rtoks.begin(), rtoks.end());
                        }
                    }
                }

                /* Leading non-numeric tokens are parameter column names; remaining tokens are numeric row entries. */
                std::size_t val_start = 0u;
                while (val_start < raw_data_toks.size()) {
                    const std::string& tk = raw_data_toks[val_start];
                    double probe = 0.0;
                    const bool looks_num =
                        !tk.empty() && (std::isdigit(static_cast<unsigned char>(tk[0])) ||
                                        tk[0] == '+' || tk[0] == '-' || tk[0] == '.') &&
                        eval_value(line.line_no, tk, local_params, probe).ok();
                    if (looks_num) break;
                    dt.param_names.push_back(to_lower(tk));
                    ++val_start;
                }
                if (dt.param_names.empty()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument,
                                    ".DATA '" + dt.name + "' requires at least one parameter column name");
                }
                const std::size_t ncols = dt.param_names.size();
                std::vector<double> flat_vals;
                for (std::size_t k = val_start; k < raw_data_toks.size(); ++k) {
                    double v = 0.0;
                    if (auto d = eval_value(line.line_no, raw_data_toks[k], local_params, v); !d.ok()) return d;
                    flat_vals.push_back(v);
                }
                if (flat_vals.empty() || (flat_vals.size() % ncols) != 0u) {
                    return line_err(line.line_no, StatusCode::InvalidArgument,
                                    ".DATA '" + dt.name + "' value count must be a positive multiple of column count");
                }
                for (std::size_t r = 0; r < flat_vals.size(); r += ncols) {
                    dt.rows.emplace_back(flat_vals.begin() + static_cast<std::ptrdiff_t>(r),
                                         flat_vals.begin() + static_cast<std::ptrdiff_t>(r + ncols));
                }
                /* Seed unset parameters from row 0 so the base deck elaborates cleanly. */
                for (std::size_t c = 0; c < ncols; ++c) {
                    const std::string& pname = dt.param_names[c];
                    if (local_params.find(pname) == local_params.end()) {
                        local_params[pname] = dt.rows[0][c];
                        state.global_params[pname] = dt.rows[0][c];
                    }
                }
                if (state.active_data_table.empty()) {
                    state.active_data_table = dt.name;
                }
                state.data_tables.push_back(std::move(dt));
                continue;
            }
            if (cmd == ".enddata") {
                continue;
            }
            if (cmd == ".ends") {
                return line_err(line.line_no, StatusCode::InvalidArgument, "stray .ENDS without matching .SUBCKT");
            }
            remaining.push_back(line);
        } else {
            if (!is_active()) continue;
            remaining.push_back(line);
        }
    }
    if (!if_stack.empty()) {
        return Diagnostic::error(StatusCode::InvalidArgument, "unterminated .IF block (missing .ENDIF)");
    }
    if (splice_out != nullptr) {
        return Diagnostic::success();
    }

    /* Fixpoint pass for forward-referenced .PARAM assignments (e.g. TLC555.LIB). */
    while (!deferred_params.empty()) {
        std::vector<LogicalLine> still_pending;
        Diagnostic last_err = Diagnostic::success();
        bool progressed = false;
        for (const auto& pline : deferred_params) {
            const auto ptoks = tokenize_spice_line(pline.text);
            auto d = parse_param_assignments(pline.line_no, ptoks, 1u, local_params, locked_ptr);
            if (d.ok()) {
                progressed = true;
                if (scope_prefix.empty()) {
                    for (const auto& [k, v] : local_params) state.global_params[k] = v;
                }
            } else {
                last_err = std::move(d);
                still_pending.push_back(pline);
            }
        }
        if (!progressed) {
            return last_err;
        }
        deferred_params = std::move(still_pending);
    }

    /* Evaluate .MODEL directives after all .PARAM / .TEMP / .OPTION lines in scope have settled. */
    for (const auto& mline : deferred_models) {
        BaseDirGuard bg(state.parse_opts.base_dir, mline.base_dir);
        const auto mtoks = tokenize_spice_line(mline.text);
        if (auto d = parse_model_directive(mline.line_no, mtoks, local_params, state); !d.ok()) {
            return d;
        }
    }

    /* Second pass: elaborate elements first, then top-level analysis & control directives. */
    std::vector<LogicalLine> control_lines;
    for (const auto& line : remaining) {
        BaseDirGuard bg(state.parse_opts.base_dir, line.base_dir);
        const auto tokens = tokenize_spice_line(line.text);
        if (tokens.empty()) continue;
        if (tokens[0][0] == '.') {
            if (to_lower(tokens[0]) == ".connect") {
                if (tokens.size() < 3u) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".CONNECT requires <node1> <node2>");
                }
                const NodeId n1 = state.resolve_node(tokens[1], scope_prefix, port_map);
                const NodeId n2 = state.resolve_node(tokens[2], scope_prefix, port_map);
                if (n1.value != n2.value) {
                    const std::string cid = "V__connect_" + std::to_string(++state.connect_counter);
                    state.circuit.elements.push_back(core::VoltageSourceSpec{cid, n1, n2, 0.0, {0.0, 0.0}, std::nullopt});
                }
                continue;
            }
            control_lines.push_back(line);
        } else {
            if (auto d = elaborate_element_line(line, tokens, scope_prefix, port_map, local_params, state); !d.ok()) {
                return d;
            }
        }
    }

    auto strip_data_clause = [&](const std::vector<std::string>& raw_toks,
                                 std::vector<std::string>& out_toks,
                                 std::string& out_data_name) {
        out_toks.clear();
        out_data_name.clear();
        for (std::size_t i = 0; i < raw_toks.size(); ++i) {
            const std::string low = to_lower(raw_toks[i]);
            if (low.rfind("data=", 0) == 0) {
                out_data_name = to_lower(unquote(raw_toks[i].substr(5u)));
                continue;
            }
            if (low == "data" && i + 1u < raw_toks.size()) {
                out_data_name = to_lower(unquote(raw_toks[++i]));
                continue;
            }
            out_toks.push_back(raw_toks[i]);
        }
    };

    auto parse_freq_spec_tokens = [&](std::size_t line_no,
                                      const std::vector<std::string>& toks,
                                      std::size_t start_i,
                                      std::vector<double>& out_freqs,
                                      std::size_t& out_next_i) -> Diagnostic {
        if (start_i >= toks.size()) {
            return line_err(line_no, StatusCode::InvalidArgument, "missing frequency sweep specification");
        }
        if (to_lower(toks[start_i]) == "list") {
            out_freqs.clear();
            std::size_t i = start_i + 1u;
            while (i < toks.size()) {
                const std::string tlow = to_lower(toks[i]);
                if (tlow.find('=') != std::string::npos) break;
                double f = 0.0;
                if (!eval_value(line_no, toks[i], local_params, f).ok()) break;
                if (f <= 0.0) {
                    return line_err(line_no, StatusCode::InvalidArgument, "frequency LIST entries must be > 0");
                }
                out_freqs.push_back(f);
                ++i;
            }
            if (out_freqs.empty()) {
                return line_err(line_no, StatusCode::InvalidArgument, "frequency LIST requires at least one frequency");
            }
            out_next_i = i;
            return Diagnostic::success();
        }
        if (start_i + 3u >= toks.size()) {
            return line_err(line_no, StatusCode::InvalidArgument, "frequency sweep requires <LIN|DEC|OCT> <n> <fstart> <fstop>");
        }
        out_next_i = start_i + 4u;
        return parse_frequency_grid(line_no, toks[start_i], toks[start_i + 1u], toks[start_i + 2u], toks[start_i + 3u],
                                    local_params, out_freqs);
    };

    for (const auto& line : control_lines) {
        BaseDirGuard bg(state.parse_opts.base_dir, line.base_dir);
        const auto raw_tokens = tokenize_spice_line(line.text);
        if (raw_tokens.empty()) continue;
        const std::string cmd = to_lower(raw_tokens[0]);
        if (!scope_prefix.empty() && cmd != ".ic" && cmd != ".dcvolt" && cmd != ".nodeset" &&
            cmd != ".options" && cmd != ".option" && cmd != ".opt") {
            return line_err(line.line_no, StatusCode::InvalidArgument, "analysis/control directive '" + cmd + "' not allowed inside .SUBCKT");
        }
        std::vector<std::string> tokens;
        std::string data_ref;
        if (cmd == ".op" || cmd == ".dc" || cmd == ".ac" || cmd == ".tran" || cmd == ".step") {
            strip_data_clause(raw_tokens, tokens, data_ref);
            if (!data_ref.empty()) state.active_data_table = data_ref;
        } else {
            tokens = raw_tokens;
        }

        if (cmd == ".op") {
            state.analyses.push_back(OpCommand{});
        } else if (cmd == ".dc") {
            if (tokens.size() == 1u && !data_ref.empty()) {
                /* .DC DATA=<name>: table-driven OP/sweep execution */
                state.analyses.push_back(OpCommand{});
                continue;
            }
            /* Supported .DC forms:
             *   .DC [LIN|DEC|OCT] <src|TEMP|PARAM name> <start> <stop> <step|pts> [src2 start2 stop2 step2]
             *   .DC <src|TEMP|PARAM name> LIST <v1> [v2 ...] */
            std::size_t di = 1u;
            std::string sw_mode = "lin";
            if (di < tokens.size()) {
                const std::string t1 = to_lower(tokens[di]);
                if (t1 == "lin" || t1 == "dec" || t1 == "oct") {
                    sw_mode = t1;
                    ++di;
                }
            }
            if (di >= tokens.size()) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".DC missing sweep target");
            }
            DcCommand dc{};
            const std::string target_low = to_lower(tokens[di]);
            if (target_low == "temp") {
                dc.kind = DcSweepKind::Temp;
                dc.source_id = "temp";
                ++di;
            } else if (target_low == "param") {
                if (di + 1u >= tokens.size()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".DC PARAM missing parameter name");
                }
                dc.kind = DcSweepKind::Param;
                dc.source_id = to_lower(tokens[di + 1u]);
                di += 2u;
            } else if ([&]() {
                if (state.global_params.find(target_low) == state.global_params.end() &&
                    local_params.find(target_low) == local_params.end()) {
                    return false;
                }
                for (const auto& elem : state.circuit.elements) {
                    if (to_lower(core::element_id(elem)) == target_low) return false;
                }
                return true;
            }()) {
                dc.kind = DcSweepKind::Param;
                dc.source_id = target_low;
                ++di;
            } else {
                dc.kind = DcSweepKind::Source;
                dc.source_id = tokens[di++];
            }

            if (di < tokens.size() && to_lower(tokens[di]) == "list") {
                ++di;
                while (di < tokens.size()) {
                    double v = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[di++], local_params, v); !d.ok()) return d;
                    dc.sweep_values.push_back(v);
                }
                if (dc.sweep_values.empty()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".DC LIST requires at least one value");
                }
                dc.start = dc.sweep_values.front();
                dc.stop = dc.sweep_values.back();
                dc.step = 1.0;
            } else {
                if (di + 2u >= tokens.size()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument,
                                    ".DC requires <src|TEMP|PARAM name> <start> <stop> <step> [src2 start2 stop2 step2]");
                }
                if (auto d = eval_value(line.line_no, tokens[di], local_params, dc.start); !d.ok()) return d;
                if (auto d = eval_value(line.line_no, tokens[di + 1u], local_params, dc.stop); !d.ok()) return d;
                if (auto d = eval_value(line.line_no, tokens[di + 2u], local_params, dc.step); !d.ok()) return d;
                di += 3u;
                if (sw_mode == "dec" || sw_mode == "oct") {
                    StepSpec st{};
                    st.sweep_type = (sw_mode == "dec") ? StepSweepType::Decade : StepSweepType::Octave;
                    st.start = dc.start;
                    st.stop = dc.stop;
                    st.step_or_points = dc.step;
                    if (auto d = expand_step_values(st, dc.sweep_values); !d.ok()) {
                        return line_err(line.line_no, d.code, d.message);
                    }
                }
                while (di < tokens.size()) {
                    const std::size_t oeq = tokens[di].find('=');
                    if (oeq == std::string::npos) break;
                    const std::string ok = to_lower(tokens[di].substr(0, oeq));
                    if (ok == "restart" || ok == "sweep" || ok == "data") {
                        ++di;
                        continue;
                    }
                    break;
                }
                if (di + 2u < tokens.size() && to_lower(tokens[di + 1u]) == "list") {
                    dc.source2_id = tokens[di];
                    di += 2u;
                    while (di < tokens.size()) {
                        const std::size_t oeq = tokens[di].find('=');
                        if (oeq != std::string::npos) {
                            const std::string ok = to_lower(tokens[di].substr(0, oeq));
                            if (ok == "restart" || ok == "sweep" || ok == "data") {
                                ++di;
                                continue;
                            }
                        }
                        double v2 = 0.0;
                        if (auto d = eval_value(line.line_no, tokens[di++], local_params, v2); !d.ok()) return d;
                        dc.sweep_values2.push_back(v2);
                    }
                    if (dc.sweep_values2.empty()) {
                        return line_err(line.line_no, StatusCode::InvalidArgument,
                                        ".DC secondary LIST requires at least one value");
                    }
                    dc.start2 = dc.sweep_values2.front();
                    dc.stop2 = dc.sweep_values2.back();
                    dc.step2 = 1.0;
                } else if (di + 3u < tokens.size()) {
                    dc.source2_id = tokens[di];
                    if (auto d = eval_value(line.line_no, tokens[di + 1u], local_params, dc.start2); !d.ok()) return d;
                    if (auto d = eval_value(line.line_no, tokens[di + 2u], local_params, dc.stop2); !d.ok()) return d;
                    if (auto d = eval_value(line.line_no, tokens[di + 3u], local_params, dc.step2); !d.ok()) return d;
                    di += 4u;
                    while (di < tokens.size()) {
                        const std::size_t oeq = tokens[di].find('=');
                        if (oeq == std::string::npos) break;
                        const std::string ok = to_lower(tokens[di].substr(0, oeq));
                        if (ok == "restart" || ok == "sweep" || ok == "data") {
                            ++di;
                            continue;
                        }
                        break;
                    }
                }
                if (di < tokens.size()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument,
                                    ".DC secondary sweep requires <src2> <start2> <stop2> <step2>");
                }
            }
            state.analyses.push_back(std::move(dc));
        } else if (cmd == ".ac") {
            AcCommand ac{};
            if (tokens.size() == 1u && !data_ref.empty()) {
                const std::string dlow = to_lower(data_ref);
                const DataTableSpec* found = nullptr;
                for (const auto& dt : state.data_tables) {
                    if (to_lower(dt.name) == dlow) {
                        found = &dt;
                        break;
                    }
                }
                if (found != nullptr && !found->rows.empty()) {
                    std::size_t fcol = 0u;
                    for (std::size_t ci = 0u; ci < found->param_names.size(); ++ci) {
                        const std::string cn = to_lower(found->param_names[ci]);
                        if (cn == "freq" || cn == "frequency" || cn == "f") {
                            fcol = ci;
                            break;
                        }
                    }
                    for (const auto& row : found->rows) {
                        if (fcol < row.size() && std::isfinite(row[fcol]) && row[fcol] > 0.0) {
                            ac.frequencies_hz.push_back(row[fcol]);
                        }
                    }
                }
                if (ac.frequencies_hz.empty()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument,
                                    ".AC DATA='" + data_ref + "' has no positive frequency rows");
                }
                state.analyses.push_back(std::move(ac));
            } else {
                std::size_t next_i = 0u;
                if (auto d = parse_freq_spec_tokens(line.line_no, tokens, 1u, ac.frequencies_hz, next_i); !d.ok()) {
                    return d;
                }
                while (next_i < tokens.size() && tokens[next_i].find('=') != std::string::npos) {
                    ++next_i;
                }
                if (next_i != tokens.size()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".AC requires <LIN|DEC|OCT> <n> <fstart> <fstop> or LIST <f1...>");
                }
                state.analyses.push_back(std::move(ac));
            }
        } else if (cmd == ".tran") {
            if (tokens.size() < 2u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".TRAN requires <tstop> or <tstep> <tstop> [tstart [tmax]] [UIC]");
            }
            TranCommand tr{};
            std::vector<double> tnums;
            bool has_kw_tstep = false, has_kw_tstop = false, has_kw_tmax = false;
            double kw_tstep = 0.0, kw_tstop = 0.0, kw_tmax = 0.0;
            for (std::size_t i = 1u; i < tokens.size(); ++i) {
                const std::string low = to_lower(tokens[i]);
                if (low == "uic" || low == "noop" || low == "startup" || low == "steady" || low == "nodiscard") {
                    if (low == "uic" || low == "noop") tr.uic = true;
                    continue;
                }
                const std::size_t eq = tokens[i].find('=');
                if (eq != std::string::npos) {
                    const std::string k = to_lower(tokens[i].substr(0, eq));
                    const std::string vs = tokens[i].substr(eq + 1u);
                    if (k == "noisefmax" || k == "noisefmin" || k == "noiseseed" ||
                        k == "noisescale" || k == "noisealpha" || k == "noiseamp" ||
                        k == "method" || k == "maxord" || k == "uic" || k == "tstart") {
                        if (k == "uic") {
                            const std::string vl = to_lower(vs);
                            if (vl == "1" || vl == "true" || vl == "yes") tr.uic = true;
                        }
                        continue;
                    }
                    if (k == "tstep" || k == "tstop" || k == "tmax") {
                        double kv = 0.0;
                        if (auto d = eval_value(line.line_no, vs, local_params, kv); !d.ok()) return d;
                        if (k == "tstep") { kw_tstep = kv; has_kw_tstep = true; }
                        else if (k == "tstop") { kw_tstop = kv; has_kw_tstop = true; }
                        else { kw_tmax = kv; has_kw_tmax = true; }
                        continue;
                    }
                }
                double v = 0.0;
                if (auto d = eval_value(line.line_no, tokens[i], local_params, v); !d.ok()) return d;
                tnums.push_back(v);
            }
            if (has_kw_tstop) {
                tr.stop_s = kw_tstop;
                tr.step_s = has_kw_tstep ? kw_tstep : ((tr.stop_s > 0.0) ? (tr.stop_s / 100.0) : 0.0);
                if (has_kw_tmax) tr.max_step_s = kw_tmax;
            } else if (tnums.size() == 1u) {
                tr.stop_s = tnums[0];
                tr.step_s = (tr.stop_s > 0.0) ? (tr.stop_s / 100.0) : 0.0;
            } else if (tnums.size() >= 2u) {
                tr.step_s = tnums[0];
                tr.stop_s = tnums[1];
                if (tnums.size() >= 4u) tr.max_step_s = tnums[3];
                if (tr.step_s <= 0.0 && tr.stop_s > 0.0) {
                    tr.step_s = (tr.max_step_s > 0.0) ? std::min(tr.max_step_s, tr.stop_s / 10.0)
                                                      : (tr.stop_s / 100.0);
                }
            } else {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".TRAN requires numeric stop time");
            }
            state.analyses.push_back(std::move(tr));
        } else if (cmd == ".tf") {
            if (tokens.size() != 3u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".TF requires v(out[,ref]) <input_src>");
            }
            TfCommand tf{};
            if (auto d = parse_voltage_port_token(line.line_no, tokens[1], scope_prefix, port_map, state, tf.out_p, tf.out_n); !d.ok()) return d;
            tf.input_source_id = tokens[2];
            state.analyses.push_back(std::move(tf));
        } else if (cmd == ".noise") {
            if (tokens.size() < 5u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".NOISE requires v(out[,ref]) <src> <LIN|DEC|OCT|LIST> ...");
            }
            NoiseCommand ns{};
            if (auto d = parse_voltage_port_token(line.line_no, tokens[1], scope_prefix, port_map, state, ns.out_p, ns.out_n); !d.ok()) return d;
            ns.input_source_id = tokens[2];
            std::size_t next_i = 0u;
            if (auto d = parse_freq_spec_tokens(line.line_no, tokens, 3u, ns.frequencies_hz, next_i); !d.ok()) {
                return d;
            }
            if (next_i != tokens.size()) {
                double pts_summary = 0.0;
                if (next_i + 1u == tokens.size() &&
                    eval_value(line.line_no, tokens[next_i], local_params, pts_summary).ok() &&
                    std::isfinite(pts_summary) && pts_summary >= 0.0) {
                    ++next_i;
                } else {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".NOISE unexpected trailing token '" + tokens[next_i] + "'");
                }
            }
            state.analyses.push_back(std::move(ns));
        } else if (cmd == ".sens") {
            if (tokens.size() < 2u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".SENS requires v(out[,ref]) [elem] [AC <sweep>]");
            }
            /* Detect Xyce keyword .SENS syntax: .SENS objvars=... objfunc={...} param=R1:R,... */
            bool is_xyce_kw_sens = false;
            for (std::size_t ti = 1u; ti < tokens.size(); ++ti) {
                const std::size_t eq = tokens[ti].find('=');
                if (eq != std::string::npos) {
                    const std::string k = to_lower(tokens[ti].substr(0, eq));
                    if (k == "objvars" || k == "objfunc" || k == "param" ||
                        k == "acobjfunc" || k == "sensdevname") {
                        is_xyce_kw_sens = true;
                        break;
                    }
                }
            }
            if (is_xyce_kw_sens) {
                SensCommand sn{};
                bool has_node_obj = false;
                for (std::size_t ti = 1u; ti < tokens.size(); ++ti) {
                    const std::size_t eq = tokens[ti].find('=');
                    if (eq == std::string::npos) continue;
                    const std::string k = to_lower(tokens[ti].substr(0, eq));
                    const std::string raw_v = trim(tokens[ti].substr(eq + 1u));
                    if (k == "objvars" && !raw_v.empty() && !has_node_obj) {
                        const std::size_t comma = raw_v.find(',');
                        const std::string first_obj = trim(comma == std::string::npos ? raw_v : raw_v.substr(0, comma));
                        if (!first_obj.empty()) {
                            const std::string resolved = state.resolve_node_name(first_obj, scope_prefix, port_map);
                            /* Only bind to an already-existing circuit node to avoid phantom unconnected nodes. */
                            for (std::size_t ni = 1u; ni < state.circuit.nodes.size(); ++ni) {
                                if (state.circuit.nodes[ni] == resolved) {
                                    sn.out_p = NodeId{static_cast<std::uint32_t>(ni)};
                                    sn.out_n = NodeId{0};
                                    has_node_obj = true;
                                    break;
                                }
                            }
                        }
                    } else if ((k == "objfunc" || k == "acobjfunc") && !raw_v.empty() && !has_node_obj) {
                        /* Look for a V(node) reference inside an expression like {V(2)} without creating new nodes. */
                        const std::string low_v = to_lower(raw_v);
                        const std::size_t vpos = low_v.find("v(");
                        if (vpos != std::string::npos) {
                            const std::size_t rpos = low_v.find(')', vpos + 2u);
                            if (rpos != std::string::npos) {
                                std::string inner = trim(raw_v.substr(vpos + 2u, rpos - (vpos + 2u)));
                                const std::size_t cm = inner.find(',');
                                if (cm != std::string::npos) inner = trim(inner.substr(0, cm));
                                const std::string resolved = state.resolve_node_name(inner, scope_prefix, port_map);
                                for (std::size_t ni = 1u; ni < state.circuit.nodes.size(); ++ni) {
                                    if (state.circuit.nodes[ni] == resolved) {
                                        sn.out_p = NodeId{static_cast<std::uint32_t>(ni)};
                                        sn.out_n = NodeId{0};
                                        has_node_obj = true;
                                        break;
                                    }
                                }
                            }
                        }
                    } else if (k == "param" && !raw_v.empty() && sn.target_element.empty()) {
                        const std::size_t comma = raw_v.find(',');
                        std::string first_p = trim(comma == std::string::npos ? raw_v : raw_v.substr(0, comma));
                        const std::size_t colon = first_p.find(':');
                        if (colon != std::string::npos) first_p = first_p.substr(0, colon);
                        if (!first_p.empty()) {
                            sn.target_element = scope_prefix.empty() ? first_p : (scope_prefix + "." + first_p);
                        }
                    }
                }
                /* Push SensCommand only when a real voltage objective node was resolved (otherwise companion .DC/.AC/.TRAN drives the deck). */
                if (has_node_obj && sn.out_p != sn.out_n) {
                    state.analyses.push_back(std::move(sn));
                }
            } else {
                SensCommand sn{};
                if (auto d = parse_voltage_port_token(line.line_no, tokens[1], scope_prefix, port_map, state, sn.out_p, sn.out_n); !d.ok()) return d;
                std::size_t si = 2u;
                if (si < tokens.size() && to_lower(tokens[si]) != "ac") {
                    sn.target_element = scope_prefix.empty() ? tokens[si] : (scope_prefix + "." + tokens[si]);
                    ++si;
                }
                if (si < tokens.size() && to_lower(tokens[si]) == "ac") {
                    std::size_t next_i = 0u;
                    if (auto d = parse_freq_spec_tokens(line.line_no, tokens, si + 1u, sn.ac_frequencies_hz, next_i); !d.ok()) {
                        return d;
                    }
                    if (next_i != tokens.size()) {
                        return line_err(line.line_no, StatusCode::InvalidArgument, ".SENS AC unexpected trailing token '" + tokens[next_i] + "'");
                    }
                }
                state.analyses.push_back(std::move(sn));
            }
        } else if (cmd == ".dcmatch") {
            if (tokens.size() < 2u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".DCMATCH requires v(out[,ref]) [sigma=<val>]");
            }
            DcMatchCommand dm{};
            if (auto d = parse_voltage_port_token(line.line_no, tokens[1], scope_prefix, port_map, state, dm.out_p, dm.out_n); !d.ok()) return d;
            for (std::size_t i = 2u; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq != std::string::npos && to_lower(tokens[i].substr(0, eq)) == "sigma") {
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, dm.resistor_rel_sigma); !d.ok()) return d;
                }
            }
            state.analyses.push_back(std::move(dm));
        } else if (cmd == ".sp") {
            SpCommand sp{};
            std::size_t port_start = 0u;
            if (auto d = parse_freq_spec_tokens(line.line_no, tokens, 1u, sp.frequencies_hz, port_start); !d.ok()) {
                return d;
            }
            double z0 = 50.0;
            bool z0_explicit = false;
            bool noise_flag_seen = false;
            for (std::size_t i = port_start; i < tokens.size(); ++i) {
                const std::string low = to_lower(tokens[i]);
                if (!noise_flag_seen && (low == "donoise" || low == "0" || low == "1")) {
                    noise_flag_seen = true;
                    continue;
                }
                if (noise_flag_seen) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".SP unexpected trailing token '" + tokens[i] + "' after DONOISE");
                }
                const std::size_t eq = tokens[i].find('=');
                if (eq != std::string::npos) {
                    const std::string k = to_lower(tokens[i].substr(0, eq));
                    const std::string val = tokens[i].substr(eq + 1u);
                    if (k == "z0" || k == "r0") {
                        if (auto d = eval_value(line.line_no, val, local_params, z0); !d.ok()) return d;
                        z0_explicit = true;
                    } else if (k == "port" || k == "p") {
                        NodeId pp{0}, pn{0};
                        if (auto d = parse_voltage_port_token(line.line_no, val, scope_prefix, port_map, state, pp, pn); !d.ok()) return d;
                        sp.ports.push_back(SpPortDecl{pp, pn, z0});
                    } else {
                        return line_err(line.line_no, StatusCode::InvalidArgument, ".SP unsupported option '" + tokens[i] + "'");
                    }
                } else {
                    NodeId pp{0}, pn{0};
                    if (auto d = parse_voltage_port_token(line.line_no, tokens[i], scope_prefix, port_map, state, pp, pn); !d.ok()) return d;
                    sp.ports.push_back(SpPortDecl{pp, pn, z0});
                }
            }
            if (sp.ports.empty() && !state.declared_ports.empty()) {
                sp.ports = state.declared_ports;
            }
            if (z0_explicit) {
                for (auto& pt : sp.ports) pt.z0_ohms = z0;
            }
            if (sp.ports.empty()) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".SP requires at least one PORT (or P-element)");
            }
            state.analyses.push_back(std::move(sp));
        } else if (cmd == ".stb") {
            if (tokens.size() < 4u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".STB requires <probe_vsrc> <LIN|DEC|OCT|LIST> ...");
            }
            StbCommand stb{};
            std::vector<std::string> freq_toks;
            freq_toks.reserve(tokens.size());
            for (std::size_t i = 1u; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq != std::string::npos && to_lower(tokens[i].substr(0u, eq)) == "probe") {
                    stb.probe_source_id = unquote(tokens[i].substr(eq + 1u));
                    continue;
                }
                freq_toks.push_back(tokens[i]);
            }
            std::size_t freq_start = 0u;
            if (stb.probe_source_id.empty()) {
                if (freq_toks.empty()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".STB missing probe source");
                }
                stb.probe_source_id = freq_toks[0];
                freq_start = 1u;
            }
            std::size_t next_i = 0u;
            if (auto d = parse_freq_spec_tokens(line.line_no, freq_toks, freq_start, stb.frequencies_hz, next_i); !d.ok()) {
                return d;
            }
            if (next_i != freq_toks.size()) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".STB unexpected trailing token '" + freq_toks[next_i] + "'");
            }
            state.analyses.push_back(std::move(stb));
        } else if (cmd == ".pz") {
            if (tokens.size() < 5u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".PZ requires <in_p> <in_n> <out_p> <out_n> [VOL|CUR] [PZ|POL|ZER]");
            }
            PzCommand pz{};
            pz.in_p = state.resolve_node(tokens[1], scope_prefix, port_map);
            pz.in_n = state.resolve_node(tokens[2], scope_prefix, port_map);
            pz.out_p = state.resolve_node(tokens[3], scope_prefix, port_map);
            pz.out_n = state.resolve_node(tokens[4], scope_prefix, port_map);
            for (std::size_t i = 5u; i < tokens.size(); ++i) {
                const std::string t = to_lower(tokens[i]);
                if (t == "pol") { pz.compute_poles = true; pz.compute_zeros = false; }
                else if (t == "zer") { pz.compute_poles = false; pz.compute_zeros = true; }
                else if (t == "pz") { pz.compute_poles = true; pz.compute_zeros = true; }
                else if (t == "vol") { pz.input_is_voltage = true; }
                else if (t == "cur") { pz.input_is_voltage = false; }
            }
            state.analyses.push_back(std::move(pz));
        } else if (cmd == ".disto") {
            if (tokens.size() < 4u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".DISTO requires <LIN|DEC|OCT|LIST> ... [<f2overf1>]");
            }
            DistoCommand ds{};
            std::size_t next_i = 0u;
            if (auto d = parse_freq_spec_tokens(line.line_no, tokens, 1u, ds.frequencies_hz, next_i); !d.ok()) {
                return d;
            }
            if (next_i < tokens.size()) {
                double ratio = 0.0;
                if (auto d = eval_value(line.line_no, tokens[next_i], local_params, ratio); !d.ok()) return d;
                if (!(ratio > 0.0 && ratio < 1.0)) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".DISTO f2overf1 ratio must satisfy 0 < f2/f1 < 1");
                }
                ds.f2_over_f1 = ratio;
                ++next_i;
            }
            if (next_i != tokens.size()) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".DISTO unexpected trailing token '" + tokens[next_i] + "'");
            }
            state.analyses.push_back(std::move(ds));
        } else if (cmd == ".four") {
            if (tokens.size() < 3u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".FOUR requires <freq_hz> <signal> [<signal2> ... | harmonics]");
            }
            FourCommand f{};
            if (auto d = eval_value(line.line_no, tokens[1], local_params, f.fundamental_hz); !d.ok()) return d;
            f.signal_id = to_lower(tokens[2]);
            for (std::size_t i = 3u; i < tokens.size(); ++i) {
                double nh = 0.0;
                if (i + 1u == tokens.size() && eval_value(line.line_no, tokens[i], local_params, nh).ok() && nh >= 1.0) {
                    f.harmonics = static_cast<std::size_t>(std::round(nh));
                } else {
                    f.extra_signals.push_back(to_lower(tokens[i]));
                }
            }
            state.analyses.push_back(std::move(f));
        } else if (cmd == ".fft") {
            if (tokens.size() < 2u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".FFT requires <signal> [N=1024]");
            }
            FftCommand f{};
            f.signal_id = to_lower(tokens[1]);
            for (std::size_t i = 2u; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    double n_val = 1024.0;
                    if (auto d = eval_value(line.line_no, tokens[i], local_params, n_val); !d.ok()) return d;
                    f.n_points = static_cast<std::size_t>(std::llround(n_val));
                    continue;
                }
                const std::string k = to_lower(tokens[i].substr(0, eq));
                const std::string vstr = tokens[i].substr(eq + 1u);
                if (k == "np" || k == "n" || k == "points") {
                    double n_val = 1024.0;
                    if (auto d = eval_value(line.line_no, vstr, local_params, n_val); !d.ok()) return d;
                    f.n_points = static_cast<std::size_t>(std::llround(n_val));
                } else if (k == "format") {
                    f.format = to_lower(vstr);
                } else if (k == "window") {
                    f.window = to_lower(vstr);
                } else if (k == "freq" || k == "f0" || k == "fund") {
                    if (auto d = eval_value(line.line_no, vstr, local_params, f.fundamental_hz); !d.ok()) return d;
                } else if (k == "start" || k == "from") {
                    double s_val = 0.0;
                    if (auto d = eval_value(line.line_no, vstr, local_params, s_val); !d.ok()) return d;
                    f.start_s = s_val;
                } else if (k == "stop" || k == "to") {
                    double e_val = 0.0;
                    if (auto d = eval_value(line.line_no, vstr, local_params, e_val); !d.ok()) return d;
                    f.stop_s = e_val;
                }
            }
            state.analyses.push_back(std::move(f));
        } else if (cmd == ".mc") {
            if (tokens.size() < 2u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".MC requires <runs> [seed=42] [sigma=0.05]");
            }
            McCommand mc{};
            double runs_d = 16.0;
            if (auto d = eval_value(line.line_no, tokens[1], local_params, runs_d); !d.ok()) return d;
            mc.runs = static_cast<std::size_t>(std::max(1.0, std::round(runs_d)));
            for (std::size_t i = 2u; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq != std::string::npos) {
                    const std::string k = to_lower(tokens[i].substr(0, eq));
                    double v = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, v); !d.ok()) return d;
                    if (k == "seed") mc.seed = static_cast<std::uint64_t>(std::llround(v));
                    else if (k == "sigma") mc.resistor_rel_sigma = v;
                }
            }
            state.analyses.push_back(std::move(mc));
        } else if (cmd == ".hb") {
            if (tokens.size() < 2u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".HB requires <freq_hz> [H=7]");
            }
            HbCommand hb{};
            if (auto d = eval_value(line.line_no, tokens[1], local_params, hb.fundamental_hz); !d.ok()) return d;
            for (std::size_t i = 2u; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                const std::string vstr = (eq == std::string::npos) ? tokens[i] : tokens[i].substr(eq + 1u);
                double h_val = 7.0;
                if (auto d = eval_value(line.line_no, vstr, local_params, h_val); !d.ok()) return d;
                hb.harmonics = static_cast<std::size_t>(std::max(1.0, std::round(h_val)));
            }
            state.analyses.push_back(std::move(hb));
        } else if (cmd == ".pss") {
            if (tokens.size() < 2u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".PSS requires <freq_hz> [STEPS=64]");
            }
            PssCommand pss{};
            std::size_t pss_start = 2u;
            if (tokens[1].find('=') != std::string::npos) {
                pss_start = 1u;
            } else {
                if (auto d = eval_value(line.line_no, tokens[1], local_params, pss.fundamental_hz); !d.ok()) return d;
            }
            const bool is_ngspice_form = (pss_start == 2u && tokens.size() >= 6u && tokens[2].find('=') == std::string::npos);
            for (std::size_t i = pss_start; i < tokens.size(); ++i) {
                const std::string tlow = to_lower(tokens[i]);
                if (tlow == "uic" || tlow == "useic") continue;
                const std::size_t eq = tokens[i].find('=');
                if (eq != std::string::npos) {
                    const std::string k = to_lower(tokens[i].substr(0, eq));
                    double s_val = 64.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, s_val); !d.ok()) return d;
                    if (k == "fund" || k == "freq" || k == "f0") {
                        pss.fundamental_hz = s_val;
                    } else if (k == "steps" || k == "nsteps" || k == "points" || k == "pss_points") {
                        pss.steps_per_period = static_cast<std::size_t>(std::clamp(std::round(s_val), 4.0, 256.0));
                    } else if (k == "tstab" || k == "tstart") {
                        pss.tstab_s = std::max(0.0, s_val);
                    }
                    continue;
                }
                if (is_ngspice_form) {
                    /* ngspice: .pss freq stab_time osc_node pss_points pss_harms sc_iter steady_coeff [uic] */
                    if (i == 4u) {
                        double pts = 64.0;
                        if (eval_value(line.line_no, tokens[i], local_params, pts).ok()) {
                            pss.steps_per_period = static_cast<std::size_t>(std::clamp(std::round(pts), 4.0, 256.0));
                        }
                    }
                    continue;
                }
                double s_val = 64.0;
                if (auto d = eval_value(line.line_no, tokens[i], local_params, s_val); !d.ok()) return d;
                pss.steps_per_period = static_cast<std::size_t>(std::max(4.0, std::round(s_val)));
            }
            if (pss.fundamental_hz <= 0.0) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".PSS requires a positive fundamental frequency");
            }
            state.analyses.push_back(std::move(pss));
        } else if (cmd == ".pac") {
            if (tokens.size() < 3u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".PAC requires <f_small_hz> <input_src> or LIN|DEC|OCT N f1 f2 ...");
            }
            PacCommand pac{};
            const std::string t1_low = to_lower(tokens[1]);
            if (t1_low == "lin" || t1_low == "dec" || t1_low == "oct") {
                std::size_t next_i = 0u;
                if (auto d = parse_freq_spec_tokens(line.line_no, tokens, 1u, pac.frequencies_hz, next_i); !d.ok()) {
                    return d;
                }
                pac.small_signal_freq_hz = pac.frequencies_hz.front();
                for (std::size_t i = next_i; i < tokens.size(); ++i) {
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) continue;
                    const std::string k = to_lower(tokens[i].substr(0, eq));
                    const std::string vstr = tokens[i].substr(eq + 1u);
                    if (k == "input" || k == "src") pac.input_source_id = vstr;
                    else if (k == "out" || k == "output") pac.output_signal = to_lower(vstr);
                    else if (k == "from") pac.from_analysis = to_lower(vstr);
                }
            } else {
                if (auto d = eval_value(line.line_no, tokens[1], local_params, pac.small_signal_freq_hz); !d.ok()) return d;
                pac.frequencies_hz.push_back(pac.small_signal_freq_hz);
                pac.input_source_id = tokens[2];
            }
            state.analyses.push_back(std::move(pac));
        } else if (cmd == ".pxf") {
            if (tokens.size() < 3u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".PXF requires <f_small_hz> v(out[,ref]) [SB=0]");
            }
            PxfCommand pxf{};
            if (auto d = eval_value(line.line_no, tokens[1], local_params, pxf.small_signal_freq_hz); !d.ok()) return d;
            if (auto d = parse_voltage_port_token(line.line_no, tokens[2], scope_prefix, port_map, state, pxf.out_p, pxf.out_n); !d.ok()) return d;
            if (tokens.size() >= 4u) {
                const std::size_t eq = tokens[3].find('=');
                const std::string vstr = (eq == std::string::npos) ? tokens[3] : tokens[3].substr(eq + 1u);
                double sb_val = 0.0;
                if (auto d = eval_value(line.line_no, vstr, local_params, sb_val); !d.ok()) return d;
                pxf.output_sideband = static_cast<int>(std::llround(sb_val));
            }
            state.analyses.push_back(std::move(pxf));
        } else if (cmd == ".pnoise") {
            if (tokens.size() < 3u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".PNOISE requires <f_small_hz> v(out[,ref]) or LIN|DEC|OCT N f1 f2 ...");
            }
            PnoiseCommand pn{};
            const std::string t1_low = to_lower(tokens[1]);
            if (t1_low == "lin" || t1_low == "dec" || t1_low == "oct") {
                std::size_t next_i = 0u;
                if (auto d = parse_freq_spec_tokens(line.line_no, tokens, 1u, pn.frequencies_hz, next_i); !d.ok()) {
                    return d;
                }
                pn.small_signal_freq_hz = pn.frequencies_hz.front();
                for (std::size_t i = next_i; i < tokens.size(); ++i) {
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) continue;
                    const std::string k = to_lower(tokens[i].substr(0, eq));
                    const std::string vstr = tokens[i].substr(eq + 1u);
                    if (k == "out" || k == "output") {
                        const std::string vlo = to_lower(vstr);
                        if (vlo.rfind("v(", 0) == 0) {
                            if (auto d = parse_voltage_port_token(line.line_no, vstr, scope_prefix, port_map, state, pn.out_p, pn.out_n); !d.ok()) return d;
                        } else {
                            pn.out_p = state.resolve_node(vstr, scope_prefix, port_map);
                            pn.out_n = NodeId{0};
                        }
                    } else if (k == "input" || k == "src") {
                        pn.input_source_id = vstr;
                    } else if (k == "maxsideband") {
                        double msb = 0.0;
                        if (auto d = eval_value(line.line_no, vstr, local_params, msb); !d.ok()) return d;
                        pn.max_sideband = static_cast<int>(std::llround(msb));
                    } else if (k == "sb" || k == "sideband") {
                        double sb_val = 0.0;
                        if (auto d = eval_value(line.line_no, vstr, local_params, sb_val); !d.ok()) return d;
                        pn.output_sideband = static_cast<int>(std::llround(sb_val));
                    } else if (k == "from") {
                        pn.from_analysis = to_lower(vstr);
                    }
                }
            } else {
                if (auto d = eval_value(line.line_no, tokens[1], local_params, pn.small_signal_freq_hz); !d.ok()) return d;
                pn.frequencies_hz.push_back(pn.small_signal_freq_hz);
                if (auto d = parse_voltage_port_token(line.line_no, tokens[2], scope_prefix, port_map, state, pn.out_p, pn.out_n); !d.ok()) return d;
                if (tokens.size() >= 4u) {
                    const std::size_t eq = tokens[3].find('=');
                    const std::string vstr = (eq == std::string::npos) ? tokens[3] : tokens[3].substr(eq + 1u);
                    double sb_val = 0.0;
                    if (auto d = eval_value(line.line_no, vstr, local_params, sb_val); !d.ok()) return d;
                    pn.output_sideband = static_cast<int>(std::llround(sb_val));
                }
            }
            state.analyses.push_back(std::move(pn));
        } else if (cmd == ".qpss") {
            if (tokens.size() < 3u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".QPSS requires <f1_hz> <f2_hz> [HARMS=<n>|(h1,h2)]");
            }
            auto parse_int_pair = [&](const std::string& raw, int& out_a, int& out_b) -> bool {
                std::string s = trim(raw);
                if (s.size() >= 2u && s.front() == '(' && s.back() == ')') {
                    s = trim(s.substr(1u, s.size() - 2u));
                }
                const std::size_t comma = s.find(',');
                if (comma != std::string::npos) {
                    double va = 0.0, vb = 0.0;
                    if (!eval_value(line.line_no, trim(s.substr(0, comma)), local_params, va).ok() ||
                        !eval_value(line.line_no, trim(s.substr(comma + 1u)), local_params, vb).ok()) {
                        return false;
                    }
                    out_a = static_cast<int>(std::llround(va));
                    out_b = static_cast<int>(std::llround(vb));
                    return true;
                }
                double va = 0.0;
                if (!eval_value(line.line_no, s, local_params, va).ok()) return false;
                out_a = out_b = static_cast<int>(std::llround(va));
                return true;
            };
            QpssCommand qp{};
            if (auto d = eval_value(line.line_no, tokens[1], local_params, qp.f1_hz); !d.ok()) return d;
            if (auto d = eval_value(line.line_no, tokens[2], local_params, qp.f2_hz); !d.ok()) return d;
            for (std::size_t i = 3u; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) continue;
                const std::string k = to_lower(tokens[i].substr(0, eq));
                std::string vstr = tokens[i].substr(eq + 1u);
                if (vstr.find('(') != std::string::npos && vstr.find(')') == std::string::npos) {
                    while (i + 1u < tokens.size()) {
                        vstr += tokens[++i];
                        if (vstr.find(')') != std::string::npos) break;
                    }
                }
                if (k == "harms" || k == "nharms") {
                    int h1 = 1, h2 = 1;
                    if (!parse_int_pair(vstr, h1, h2) || h1 < 0 || h2 < 0) {
                        return line_err(line.line_no, StatusCode::InvalidArgument, "invalid HARMS in .QPSS: '" + vstr + "'");
                    }
                    qp.harms1 = static_cast<std::size_t>(h1);
                    qp.harms2 = static_cast<std::size_t>(h2);
                }
            }
            state.analyses.push_back(std::move(qp));
        } else if (cmd == ".qpac") {
            QpacCommand qpac{};
            std::size_t next_i = 1u;
            const std::string t1_low = (tokens.size() >= 2u) ? to_lower(tokens[1]) : std::string{};
            if (t1_low == "lin" || t1_low == "dec" || t1_low == "oct" || t1_low == "list") {
                if (auto d = parse_freq_spec_tokens(line.line_no, tokens, 1u, qpac.frequencies_hz, next_i); !d.ok()) {
                    return d;
                }
            }
            auto parse_lat = [&](const std::string& raw, int& out_a, int& out_b) -> bool {
                std::string s = trim(raw);
                if (s.size() >= 2u && s.front() == '(' && s.back() == ')') {
                    s = trim(s.substr(1u, s.size() - 2u));
                }
                const std::size_t comma = s.find(',');
                if (comma != std::string::npos) {
                    double va = 0.0, vb = 0.0;
                    if (!eval_value(line.line_no, trim(s.substr(0, comma)), local_params, va).ok() ||
                        !eval_value(line.line_no, trim(s.substr(comma + 1u)), local_params, vb).ok()) {
                        return false;
                    }
                    out_a = static_cast<int>(std::llround(va));
                    out_b = static_cast<int>(std::llround(vb));
                    return true;
                }
                double va = 0.0;
                if (!eval_value(line.line_no, s, local_params, va).ok()) return false;
                out_a = out_b = static_cast<int>(std::llround(va));
                return true;
            };
            for (std::size_t i = next_i; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) continue;
                const std::string k = to_lower(tokens[i].substr(0, eq));
                std::string vstr = tokens[i].substr(eq + 1u);
                if (vstr.find('(') != std::string::npos && vstr.find(')') == std::string::npos) {
                    while (i + 1u < tokens.size()) {
                        vstr += tokens[++i];
                        if (vstr.find(')') != std::string::npos) break;
                    }
                }
                if (k == "input" || k == "src" || k == "source") qpac.input_source_id = vstr;
                else if (k == "out" || k == "output") qpac.output_signal = to_lower(vstr);
                else if (k == "outlattice") {
                    if (!parse_lat(vstr, qpac.out_k1, qpac.out_k2)) {
                        return line_err(line.line_no, StatusCode::InvalidArgument, "invalid outlattice in .QPAC");
                    }
                }
            }
            state.analyses.push_back(std::move(qpac));
        } else if (cmd == ".qpnoise") {
            QpnoiseCommand qpn{};
            std::size_t next_i = 1u;
            const std::string t1_low = (tokens.size() >= 2u) ? to_lower(tokens[1]) : std::string{};
            if (t1_low == "lin" || t1_low == "dec" || t1_low == "oct" || t1_low == "list") {
                if (auto d = parse_freq_spec_tokens(line.line_no, tokens, 1u, qpn.frequencies_hz, next_i); !d.ok()) {
                    return d;
                }
            }
            auto parse_lat = [&](const std::string& raw, int& out_a, int& out_b) -> bool {
                std::string s = trim(raw);
                if (s.size() >= 2u && s.front() == '(' && s.back() == ')') {
                    s = trim(s.substr(1u, s.size() - 2u));
                }
                const std::size_t comma = s.find(',');
                if (comma != std::string::npos) {
                    double va = 0.0, vb = 0.0;
                    if (!eval_value(line.line_no, trim(s.substr(0, comma)), local_params, va).ok() ||
                        !eval_value(line.line_no, trim(s.substr(comma + 1u)), local_params, vb).ok()) {
                        return false;
                    }
                    out_a = static_cast<int>(std::llround(va));
                    out_b = static_cast<int>(std::llround(vb));
                    return true;
                }
                double va = 0.0;
                if (!eval_value(line.line_no, s, local_params, va).ok()) return false;
                out_a = out_b = static_cast<int>(std::llround(va));
                return true;
            };
            for (std::size_t i = next_i; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) continue;
                const std::string k = to_lower(tokens[i].substr(0, eq));
                std::string vstr = tokens[i].substr(eq + 1u);
                if (vstr.find('(') != std::string::npos && vstr.find(')') == std::string::npos) {
                    while (i + 1u < tokens.size()) {
                        vstr += tokens[++i];
                        if (vstr.find(')') != std::string::npos) break;
                    }
                }
                if (k == "out" || k == "output") {
                    const std::string vlo = to_lower(vstr);
                    if (vlo.rfind("v(", 0) == 0) {
                        if (auto d = parse_voltage_port_token(line.line_no, vstr, scope_prefix, port_map, state, qpn.out_p, qpn.out_n); !d.ok()) return d;
                    } else {
                        qpn.out_p = state.resolve_node(vstr, scope_prefix, port_map);
                        qpn.out_n = NodeId{0};
                    }
                } else if (k == "source" || k == "input" || k == "src") {
                    qpn.input_source_id = vstr;
                } else if (k == "outlattice") {
                    if (!parse_lat(vstr, qpn.out_k1, qpn.out_k2)) {
                        return line_err(line.line_no, StatusCode::InvalidArgument, "invalid outlattice in .QPNOISE");
                    }
                } else if (k == "inlattice") {
                    if (!parse_lat(vstr, qpn.in_k1, qpn.in_k2)) {
                        return line_err(line.line_no, StatusCode::InvalidArgument, "invalid inlattice in .QPNOISE");
                    }
                }
            }
            state.analyses.push_back(std::move(qpn));
        } else if (cmd == ".pstb") {
            /* .PSTB <LIN|DEC|OCT|LIST> <n> <f1> <f2> [PROBE=<vsrc>] [SB=<k>] */
            if (tokens.size() < 4u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".PSTB requires <LIN|DEC|OCT|LIST> ... PROBE=<vsrc> [SB=0]");
            }
            PstbCommand pstb{};
            std::size_t next_i = 0u;
            if (auto d = parse_freq_spec_tokens(line.line_no, tokens, 1u, pstb.frequencies_hz, next_i); !d.ok()) {
                return d;
            }
            for (std::size_t i = next_i; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq != std::string::npos) {
                    const std::string k = to_lower(tokens[i].substr(0, eq));
                    const std::string vstr = tokens[i].substr(eq + 1u);
                    if (k == "probe" || k == "probe_source" || k == "src") {
                        pstb.probe_source_id = vstr;
                    } else if (k == "sb" || k == "sideband") {
                        double sb_val = 0.0;
                        if (auto d = eval_value(line.line_no, vstr, local_params, sb_val); !d.ok()) return d;
                        pstb.sideband_index = static_cast<int>(std::llround(sb_val));
                    }
                } else if (pstb.probe_source_id.empty()) {
                    pstb.probe_source_id = tokens[i];
                }
            }
            if (pstb.probe_source_id.empty()) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".PSTB requires PROBE=<vsrc>");
            }
            state.analyses.push_back(std::move(pstb));
        } else if (cmd == ".envelope") {
            /* .ENVELOPE <carrier_hz> <step_s> <t_stop_s> [H=3] */
            if (tokens.size() < 4u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".ENVELOPE requires <carrier_hz> <step_s> <t_stop_s> [H=3]");
            }
            EnvelopeCommand env{};
            if (auto d = eval_value(line.line_no, tokens[1], local_params, env.carrier_hz); !d.ok()) return d;
            if (auto d = eval_value(line.line_no, tokens[2], local_params, env.step_s); !d.ok()) return d;
            if (auto d = eval_value(line.line_no, tokens[3], local_params, env.t_stop_s); !d.ok()) return d;
            for (std::size_t i = 4u; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                const std::string vstr = (eq == std::string::npos) ? tokens[i] : tokens[i].substr(eq + 1u);
                double h_val = 3.0;
                if (auto d = eval_value(line.line_no, vstr, local_params, h_val); !d.ok()) return d;
                env.harmonics = static_cast<std::size_t>(std::max(1.0, std::round(h_val)));
            }
            state.analyses.push_back(std::move(env));
        } else if (cmd == ".qpxf") {
            /* .QPXF <f_small_hz> v(out[,ref]) [OUTLATTICE=(k1,k2)] */
            if (tokens.size() < 3u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".QPXF requires <f_small_hz> v(out[,ref]) [OUTLATTICE=(k1,k2)]");
            }
            QpxfCommand qpxf{};
            if (auto d = eval_value(line.line_no, tokens[1], local_params, qpxf.small_signal_freq_hz); !d.ok()) return d;
            if (auto d = parse_voltage_port_token(line.line_no, tokens[2], scope_prefix, port_map, state, qpxf.out_p, qpxf.out_n); !d.ok()) return d;
            auto parse_lat = [&](const std::string& raw, int& out_a, int& out_b) -> bool {
                std::string s = trim(raw);
                if (s.size() >= 2u && s.front() == '(' && s.back() == ')') {
                    s = trim(s.substr(1u, s.size() - 2u));
                }
                const std::size_t comma = s.find(',');
                if (comma != std::string::npos) {
                    double va = 0.0, vb = 0.0;
                    if (!eval_value(line.line_no, trim(s.substr(0, comma)), local_params, va).ok() ||
                        !eval_value(line.line_no, trim(s.substr(comma + 1u)), local_params, vb).ok()) {
                        return false;
                    }
                    out_a = static_cast<int>(std::llround(va));
                    out_b = static_cast<int>(std::llround(vb));
                    return true;
                }
                double va = 0.0;
                if (!eval_value(line.line_no, s, local_params, va).ok()) return false;
                out_a = out_b = static_cast<int>(std::llround(va));
                return true;
            };
            for (std::size_t i = 3u; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) continue;
                const std::string k = to_lower(tokens[i].substr(0, eq));
                std::string vstr = tokens[i].substr(eq + 1u);
                if (vstr.find('(') != std::string::npos && vstr.find(')') == std::string::npos) {
                    while (i + 1u < tokens.size()) {
                        vstr += tokens[++i];
                        if (vstr.find(')') != std::string::npos) break;
                    }
                }
                if (k == "outlattice" || k == "sb") {
                    if (!parse_lat(vstr, qpxf.out_k1, qpxf.out_k2)) {
                        return line_err(line.line_no, StatusCode::InvalidArgument, "invalid outlattice in .QPXF");
                    }
                }
            }
            state.analyses.push_back(std::move(qpxf));
        } else if (cmd == ".temp") {
            if (tokens.size() < 2u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".TEMP requires temperature in Celsius");
            }
            std::vector<double> temps;
            temps.reserve(tokens.size() - 1u);
            for (std::size_t i = 1u; i < tokens.size(); ++i) {
                double tc = 27.0;
                if (auto d = eval_value(line.line_no, tokens[i], local_params, tc); !d.ok()) return d;
                temps.push_back(tc);
            }
            if (!state.parse_opts.temp_override_c.has_value()) {
                state.options.temperature_c = temps.front();
            }
            if (temps.size() > 1u && scope_prefix.empty()) {
                StepSpec st{};
                st.kind = StepKind::Temp;
                st.sweep_type = StepSweepType::List;
                st.target_name = "temp";
                st.list_values = std::move(temps);
                state.steps.push_back(std::move(st));
            }
        } else if (cmd == ".ic" || cmd == ".dcvolt" || cmd == ".nodeset") {
            const bool is_ic = (cmd == ".ic" || cmd == ".dcvolt");
            for (std::size_t i = 1u; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    if (cmd == ".dcvolt" && i + 1u < tokens.size()) {
                        double val = 0.0;
                        if (eval_value(line.line_no, tokens[i + 1u], local_params, val).ok()) {
                            NodeId np{0}, nn{0};
                            if (auto d = parse_voltage_port_token(line.line_no, tokens[i], scope_prefix, port_map, state, np, nn); !d.ok()) return d;
                            state.options.initial_conditions.emplace_back(np, val);
                            ++i;
                            continue;
                        }
                    }
                    continue;
                }
                const std::string lhs = trim(tokens[i].substr(0, eq));
                const std::string lhs_low = to_lower(lhs);
                double val = 0.0;
                if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, val); !d.ok()) return d;
                if (is_ic && lhs_low.size() >= 4u && lhs_low[0] == 'i' && lhs_low[1] == '(' && lhs_low.back() == ')') {
                    const std::string elem_ref = ElaboratorState::scoped_id(trim(lhs.substr(2u, lhs.size() - 3u)), scope_prefix);
                    state.options.initial_currents.emplace_back(elem_ref, val);
                    continue;
                }
                NodeId np{0}, nn{0};
                if (auto d = parse_voltage_port_token(line.line_no, lhs, scope_prefix, port_map, state, np, nn); !d.ok()) return d;
                if (is_ic) state.options.initial_conditions.emplace_back(np, val);
                else state.options.nodesets.emplace_back(np, val);
            }
        } else if (cmd == ".save" || cmd == ".esave" || cmd == ".probe" || cmd == ".print" || cmd == ".plot") {
            for (std::size_t i = 1u; i < tokens.size(); ++i) {
                state.options.saved_signals.push_back(to_lower(tokens[i]));
            }
        } else if (cmd == ".meas" || cmd == ".measure") {
            if (tokens.size() < 4u) {
                return line_err(line.line_no, StatusCode::InvalidArgument,
                                ".MEAS requires <domain> <name> <MAX|MIN|AVG|RMS|INTEG|PP|FIND|DERIV|WHEN|TRIG|PARAM> ...");
            }
            MeasCommand mc{};
            mc.domain = to_lower(tokens[1]);
            mc.name = tokens[2];
            const std::string fn_tok = to_lower(tokens[3]);

            auto unwrap_meas_expr = [](std::string s) -> std::string {
                s = trim(s);
                for (;;) {
                    const std::string sl = to_lower(s);
                    if (s.size() >= 2u && ((s.front() == '\'' && s.back() == '\'') ||
                                           (s.front() == '"' && s.back() == '"') ||
                                           (s.front() == '{' && s.back() == '}'))) {
                        s = trim(s.substr(1u, s.size() - 2u));
                    } else if (sl.size() > 5u && sl.rfind("par(", 0) == 0 && s.back() == ')') {
                        s = trim(s.substr(4u, s.size() - 5u));
                    } else {
                        break;
                    }
                }
                return s;
            };

            auto parse_edge_mod = [&](const std::string& tok, std::string& mode, int& occ) -> bool {
                const std::size_t eq = tok.find('=');
                if (eq == std::string::npos) return false;
                const std::string k = to_lower(tok.substr(0, eq));
                const std::string v = to_lower(tok.substr(eq + 1u));
                if (k == "rise" || k == "fall" || k == "cross") {
                    mode = k;
                    if (v == "last") {
                        occ = -1;
                    } else {
                        double num = 1.0;
                        if (eval_value(line.line_no, tok.substr(eq + 1u), local_params, num).ok()) {
                            occ = std::max(1, static_cast<int>(std::llround(num)));
                        }
                    }
                    return true;
                }
                return false;
            };

            if (fn_tok.rfind("param=", 0) == 0 || fn_tok == "param") {
                mc.func = "param";
                std::string pexpr;
                if (fn_tok.rfind("param=", 0) == 0) {
                    pexpr = tokens[3].substr(6u);
                    for (std::size_t i = 4u; i < tokens.size(); ++i) {
                        if (!pexpr.empty()) pexpr.push_back(' ');
                        pexpr += tokens[i];
                    }
                } else {
                    for (std::size_t i = 4u; i < tokens.size(); ++i) {
                        if (i == 4u && tokens[i] == "=") continue;
                        if (!pexpr.empty()) pexpr.push_back(' ');
                        pexpr += tokens[i];
                    }
                }
                mc.signal = unwrap_meas_expr(pexpr);
            } else if (fn_tok == "trig") {
                mc.func = "trig_targ";
                if (tokens.size() < 6u) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".MEAS TRIG requires signal/AT, VAL, and TARG clause");
                }
                std::size_t trig_start = 5u;
                const std::string t4_low = to_lower(tokens[4]);
                if (t4_low.rfind("at=", 0) == 0) {
                    double av = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[4].substr(3u), local_params, av); !d.ok()) return d;
                    mc.trig_at_x = av;
                } else if (t4_low == "at" && tokens.size() >= 7u && tokens[5] == "=") {
                    double av = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[6], local_params, av); !d.ok()) return d;
                    mc.trig_at_x = av;
                    trig_start = 7u;
                } else {
                    mc.signal = to_lower(unwrap_meas_expr(tokens[4]));
                }
                bool in_targ = false;
                for (std::size_t i = trig_start; i < tokens.size(); ++i) {
                    const std::string tl = to_lower(tokens[i]);
                    if (tl == "targ") {
                        in_targ = true;
                        if (i + 1u < tokens.size()) mc.targ_signal = to_lower(unwrap_meas_expr(tokens[++i]));
                        continue;
                    }
                    const std::size_t eq = tokens[i].find('=');
                    if (eq != std::string::npos) {
                        const std::string k = to_lower(tokens[i].substr(0, eq));
                        const std::string vstr = tokens[i].substr(eq + 1u);
                        if (k == "val") {
                            double v = 0.0;
                            if (auto d = eval_value(line.line_no, vstr, local_params, v); !d.ok()) return d;
                            if (!in_targ) mc.target_val = v;
                            else mc.targ_val = v;
                        } else if (k == "at" && !in_targ) {
                            double v = 0.0;
                            if (auto d = eval_value(line.line_no, vstr, local_params, v); !d.ok()) return d;
                            mc.trig_at_x = v;
                        } else if (k == "td") {
                            double v = 0.0;
                            if (auto d = eval_value(line.line_no, vstr, local_params, v); !d.ok()) return d;
                            if (!in_targ) mc.td_x = v;
                            else mc.targ_td_x = v;
                        } else if (k == "from" || k == "to") {
                            double b = 0.0;
                            if (auto d = eval_value(line.line_no, vstr, local_params, b); !d.ok()) return d;
                            if (k == "from") mc.from_x = b;
                            else mc.to_x = b;
                        } else if (!in_targ) {
                            parse_edge_mod(tokens[i], mc.edge_mode, mc.edge_occurrence);
                        } else {
                            parse_edge_mod(tokens[i], mc.targ_edge_mode, mc.targ_edge_occurrence);
                        }
                    }
                }
            } else if (fn_tok == "when") {
                mc.func = "when";
                if (tokens.size() < 5u) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".MEAS WHEN requires <signal>=<value>");
                }
                const std::size_t eq0 = tokens[4].find('=');
                std::size_t opt_start = 5u;
                std::string rhs_tok;
                if (eq0 != std::string::npos) {
                    mc.signal = to_lower(unwrap_meas_expr(tokens[4].substr(0, eq0)));
                    rhs_tok = tokens[4].substr(eq0 + 1u);
                } else if (tokens.size() >= 7u && tokens[5] == "=") {
                    mc.signal = to_lower(unwrap_meas_expr(tokens[4]));
                    rhs_tok = tokens[6];
                    opt_start = 7u;
                } else {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".MEAS WHEN requires <signal>=<value>");
                }
                double tv = 0.0;
                if (eval_value(line.line_no, rhs_tok, local_params, tv).ok()) {
                    mc.target_val = tv;
                } else {
                    mc.targ_signal = to_lower(unwrap_meas_expr(rhs_tok));
                    mc.when_has_rhs_expr = true;
                }
                for (std::size_t i = opt_start; i < tokens.size(); ++i) {
                    const std::size_t eq = tokens[i].find('=');
                    if (eq != std::string::npos) {
                        const std::string k = to_lower(tokens[i].substr(0, eq));
                        if (k == "from" || k == "to" || k == "td") {
                            double b = 0.0;
                            if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, b); !d.ok()) return d;
                            if (k == "from") mc.from_x = b;
                            else if (k == "to") mc.to_x = b;
                            else mc.td_x = b;
                        } else {
                            parse_edge_mod(tokens[i], mc.edge_mode, mc.edge_occurrence);
                        }
                    }
                }
            } else {
                if (tokens.size() < 5u) {
                    return line_err(line.line_no, StatusCode::InvalidArgument,
                                    ".MEAS requires <domain> <name> <MAX|MIN|AVG|RMS|INTEG|PP|FIND|DERIV> <signal> [AT=<x>|WHEN <sig>=<val>] [FROM=<x0>] [TO=<x1>]");
                }
                mc.func = fn_tok;
                /* Collect multi-token signal expression until AT=/FROM=/TO=/TD=/WHEN/RISE=/FALL=/CROSS= */
                std::string sig_expr;
                std::size_t i = 4u;
                auto is_meas_kw_eq = [](const std::string& tok) -> bool {
                    const std::size_t eq = tok.find('=');
                    if (eq == std::string::npos) return false;
                    const std::string k = to_lower(tok.substr(0, eq));
                    return (k == "at" || k == "from" || k == "to" || k == "td" ||
                            k == "rise" || k == "fall" || k == "cross");
                };
                while (i < tokens.size()) {
                    const std::string tl = to_lower(tokens[i]);
                    if (tl == "when" || is_meas_kw_eq(tokens[i])) break;
                    if (!sig_expr.empty()) sig_expr.push_back(' ');
                    sig_expr += tokens[i++];
                }
                mc.signal = to_lower(unwrap_meas_expr(sig_expr));
                if (i < tokens.size() && to_lower(tokens[i]) == "when") {
                    mc.func = (fn_tok == "deriv") ? "deriv_when" : "find_when";
                    ++i;
                    if (i >= tokens.size()) {
                        return line_err(line.line_no, StatusCode::InvalidArgument, ".MEAS FIND ... WHEN missing condition");
                    }
                    const std::size_t eq0 = tokens[i].find('=');
                    std::string rhs_tok;
                    if (eq0 != std::string::npos) {
                        mc.when_signal = to_lower(unwrap_meas_expr(tokens[i].substr(0, eq0)));
                        rhs_tok = tokens[i].substr(eq0 + 1u);
                        ++i;
                    } else if (i + 2u < tokens.size() && tokens[i + 1u] == "=") {
                        mc.when_signal = to_lower(unwrap_meas_expr(tokens[i]));
                        rhs_tok = tokens[i + 2u];
                        i += 3u;
                    } else {
                        return line_err(line.line_no, StatusCode::InvalidArgument, ".MEAS FIND ... WHEN requires <signal>=<value>");
                    }
                    double tv = 0.0;
                    if (eval_value(line.line_no, rhs_tok, local_params, tv).ok()) {
                        mc.target_val = tv;
                    } else {
                        mc.targ_signal = to_lower(unwrap_meas_expr(rhs_tok));
                        mc.when_has_rhs_expr = true;
                    }
                }
                for (; i < tokens.size(); ++i) {
                    const std::size_t eq = tokens[i].find('=');
                    if (eq == std::string::npos) continue;
                    const std::string k = to_lower(tokens[i].substr(0, eq));
                    if (k == "at" || k == "from" || k == "to" || k == "td") {
                        double v = 0.0;
                        if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, v); !d.ok()) return d;
                        if (k == "at") mc.at_x = v;
                        else if (k == "from") mc.from_x = v;
                        else if (k == "to") mc.to_x = v;
                        else mc.td_x = v;
                    } else {
                        parse_edge_mod(tokens[i], mc.edge_mode, mc.edge_occurrence);
                    }
                }
            }
            state.measurements.push_back(std::move(mc));
        } else if (cmd == ".options" || cmd == ".option" || cmd == ".opt") {
            for (std::size_t i = 1u; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) continue;
                const std::string k = to_lower(tokens[i].substr(0, eq));
                const std::string v = to_lower(tokens[i].substr(eq + 1u));
                if (k == "method") {
                    if (v == "trap" || v == "trapezoidal" || v == "onestep" || v == "2" || v == "7") state.options.method = "trap";
                    else if (v == "be" || v == "euler" || v == "1") state.options.method = "be";
                    else if (v == "gear" || v == "bdf" || v == "bdf2" || v == "6" || v == "8") state.options.method = "bdf2";
                    else return line_err(line.line_no, StatusCode::InvalidArgument, "unsupported .OPTIONS method=" + v);
                } else if (k == "reltol") {
                    double rt = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, rt); !d.ok()) return d;
                    if (rt > 0.0) state.options.reltol = rt;
                } else if (k == "abstol") {
                    double at = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, at); !d.ok()) return d;
                    if (at > 0.0) state.options.abstol = at;
                } else if (k == "vntol" || k == "volttol") {
                    double vt = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, vt); !d.ok()) return d;
                    if (vt > 0.0) state.options.vntol = vt;
                } else if (k == "gmin") {
                    double gm = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, gm); !d.ok()) return d;
                    if (gm >= 0.0) state.options.gmin = gm;
                } else if (k == "itl1") {
                    double itv = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, itv); !d.ok()) return d;
                    if (itv >= 1.0) state.options.itl1 = static_cast<std::size_t>(std::llround(itv));
                } else if (k == "itl4") {
                    double itv = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, itv); !d.ok()) return d;
                    if (itv >= 1.0) state.options.itl4 = static_cast<std::size_t>(std::llround(itv));
                } else if (k == "defw") {
                    double dw = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, dw); !d.ok()) return d;
                    if (dw > 0.0) state.options.defw = dw;
                } else if (k == "defl") {
                    double dl = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, dl); !d.ok()) return d;
                    if (dl > 0.0) state.options.defl = dl;
                } else if (k == "temp") {
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, state.options.temperature_c); !d.ok()) return d;
                } else if (k == "tnom") {
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, state.options.tnom_c); !d.ok()) return d;
                } else if (k == "scale") {
                    double sc = 1.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, sc); !d.ok()) return d;
                    if (sc <= 0.0) {
                        return line_err(line.line_no, StatusCode::InvalidArgument, ".OPTION SCALE must be > 0");
                    }
                    state.options.scale = sc;
                } else if (k == "zeroresistancetol") {
                    double zt = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, zt); !d.ok()) return d;
                    if (zt >= 0.0) state.options.zero_resistance_tol_ohms = zt;
                } else if (k == "gshunt") {
                    double gs = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[i].substr(eq + 1u), local_params, gs); !d.ok()) return d;
                    if (gs >= 0.0) state.options.gshunt_siemens = gs;
                }
            }
        } else if (cmd == ".step") {
            if (tokens.size() == 1u && !data_ref.empty()) {
                /* .STEP DATA=<name>: table-driven multi-parameter sweep */
                continue;
            }
            /*
             * Supported forms:
             *   .STEP PARAM <name> <start> <stop> <step>
             *   .STEP PARAM <name> LIST <v1> [v2 ...]
             *   .STEP DEC|OCT PARAM <name> <start> <stop> <pts>
             *   .STEP TEMP <start> <stop> <step>
             *   .STEP TEMP LIST <t1> [t2 ...]
             *   .STEP DATA=<table_name>
             */
            if (tokens.size() < 4u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".STEP requires PARAM|TEMP|DATA= and sweep specification");
            }
            StepSpec st{};
            std::size_t idx_tok = 1u;
            const std::string t1 = to_lower(tokens[idx_tok]);
            if (t1 == "dec") {
                st.sweep_type = StepSweepType::Decade;
                ++idx_tok;
            } else if (t1 == "oct") {
                st.sweep_type = StepSweepType::Octave;
                ++idx_tok;
            } else if (t1 == "lin") {
                st.sweep_type = StepSweepType::Linear;
                ++idx_tok;
            }
            if (idx_tok >= tokens.size()) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".STEP missing target");
            }
            const std::string kind_tok = to_lower(tokens[idx_tok++]);
            if (kind_tok == "temp") {
                st.kind = StepKind::Temp;
                st.target_name = "temp";
            } else if (kind_tok == "param") {
                st.kind = StepKind::Param;
                if (idx_tok >= tokens.size()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".STEP PARAM missing parameter name");
                }
                st.target_name = to_lower(tokens[idx_tok++]);
            } else {
                /* Bare parameter name shorthand: .STEP rload 1k 5k 1k */
                st.kind = StepKind::Param;
                st.target_name = kind_tok;
            }
            if (idx_tok >= tokens.size()) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".STEP missing sweep values");
            }
            if (to_lower(tokens[idx_tok]) == "list") {
                st.sweep_type = StepSweepType::List;
                ++idx_tok;
                for (; idx_tok < tokens.size(); ++idx_tok) {
                    double v = 0.0;
                    if (auto d = eval_value(line.line_no, tokens[idx_tok], local_params, v); !d.ok()) return d;
                    st.list_values.push_back(v);
                }
                if (st.list_values.empty()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".STEP LIST requires at least one value");
                }
            } else {
                if (idx_tok + 2u >= tokens.size()) {
                    return line_err(line.line_no, StatusCode::InvalidArgument, ".STEP requires <start> <stop> <step|pts>");
                }
                if (auto d = eval_value(line.line_no, tokens[idx_tok], local_params, st.start); !d.ok()) return d;
                if (auto d = eval_value(line.line_no, tokens[idx_tok + 1u], local_params, st.stop); !d.ok()) return d;
                if (auto d = eval_value(line.line_no, tokens[idx_tok + 2u], local_params, st.step_or_points); !d.ok()) return d;
            }
            std::vector<double> check_vals;
            if (auto d = expand_step_values(st, check_vals); !d.ok()) {
                return line_err(line.line_no, d.code, d.message);
            }
            state.steps.push_back(std::move(st));
        } else if (cmd == ".spef") {
            if (tokens.size() < 2u) {
                return line_err(line.line_no, StatusCode::InvalidArgument, ".SPEF requires file path");
            }
            state.pending_spef_files.push_back(unquote(tokens[1]));
        } else if (cmd == ".title") {
            if (line.text.size() > 6u) {
                const std::string t = trim(line.text.substr(6u));
                if (!t.empty()) state.circuit.name = unquote(t);
            }
        } else if (cmd == ".width" || cmd == ".protect" || cmd == ".unprotect" ||
                   cmd == ".noop" || cmd == ".nprint" || cmd == ".prot" || cmd == ".unprot" ||
                   cmd == ".sampling" || cmd == ".embeddedsampling" || cmd == ".lin" ||
                   cmd == ".result" || cmd == ".assert" || cmd == ".preprocess") {
            /* Standard HSPICE/PSpice/Xyce/RSpice formatting, sampling, preprocess, and RF linear-network modifiers. */
        } else {
            return line_err(line.line_no, StatusCode::Unsupported, "unsupported SPICE directive '" + tokens[0] + "'");
        }
    }
    return Diagnostic::success();
}

/* ==================== Spectre Dialect Subset Translator ==================== */
bool looks_like_spectre(const std::string& text) {
    std::istringstream iss(text);
    std::string line;
    int checked = 0;
    while (std::getline(iss, line) && checked < 25) {
        const std::string low = to_lower(trim(line));
        if (low.empty() || low.rfind("//", 0) == 0) continue;
        ++checked;
        if (low.find("simulator lang=spectre") != std::string::npos ||
            low.find("simulator lang = spectre") != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::string strip_spectre_comment(const std::string& line) {
    bool in_quote = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '"') in_quote = !in_quote;
        else if (!in_quote && line[i] == '/' && i + 1u < line.size() && line[i + 1u] == '/') {
            return line.substr(0, i);
        }
    }
    return line;
}

Diagnostic translate_spectre_to_spice(
    const std::string& text,
    std::string& out_title,
    std::vector<LogicalLine>& out_lines) {
    out_lines.clear();
    out_title = "spectre_deck";

    /* Step 1: Join backslash-continued lines and strip // comments. */
    std::vector<LogicalLine> raw_logical;
    std::istringstream iss(text);
    std::string raw;
    std::size_t line_no = 0;
    bool cont = false;
    while (std::getline(iss, raw)) {
        ++line_no;
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        if (line_no == 1u && raw.rfind("//", 0) == 0) {
            const std::string t = trim(raw.substr(2u));
            if (!t.empty()) out_title = t;
            continue;
        }
        std::string cleaned = trim(strip_spectre_comment(raw));
        if (cleaned.empty() || cleaned[0] == '*') {
            cont = false;
            continue;
        }
        bool has_bs = false;
        if (!cleaned.empty() && cleaned.back() == '\\') {
            has_bs = true;
            cleaned.pop_back();
            cleaned = trim(cleaned);
        }
        if (cont && !raw_logical.empty()) {
            raw_logical.back().text.push_back(' ');
            raw_logical.back().text += cleaned;
        } else {
            raw_logical.push_back(LogicalLine{line_no, cleaned});
        }
        cont = has_bs;
    }

    auto extract_kv_map = [](const std::vector<std::string>& toks, std::size_t start) {
        std::unordered_map<std::string, std::string> kv;
        for (std::size_t i = start; i < toks.size(); ++i) {
            const std::size_t eq = toks[i].find('=');
            if (eq != std::string::npos) {
                kv[to_lower(toks[i].substr(0, eq))] = toks[i].substr(eq + 1u);
            }
        }
        return kv;
    };

    auto parse_node_list = [](const std::string& tok) -> std::vector<std::string> {
        std::string inner = tok;
        if (inner.size() >= 2u && inner.front() == '(' && inner.back() == ')') {
            inner = inner.substr(1u, inner.size() - 2u);
        }
        return tokenize_spice_line(inner);
    };

    for (const auto& l : raw_logical) {
        const auto toks = tokenize_spice_line(l.text);
        if (toks.empty()) continue;
        const std::string t0 = to_lower(toks[0]);

        if (t0 == "simulator" || t0 == "global") {
            if (t0 == "global" && toks.size() >= 2u) {
                std::string g = ".global";
                for (std::size_t i = 1u; i < toks.size(); ++i) g += " " + toks[i];
                out_lines.push_back(LogicalLine{l.line_no, g});
            }
            continue;
        }
        if (t0 == "include" && toks.size() >= 2u) {
            out_lines.push_back(LogicalLine{l.line_no, ".include " + toks[1]});
            continue;
        }
        if (t0 == "parameters") {
            std::string p = ".param";
            for (std::size_t i = 1u; i < toks.size(); ++i) p += " " + toks[i];
            out_lines.push_back(LogicalLine{l.line_no, p});
            continue;
        }
        if (t0 == "subckt" && toks.size() >= 3u) {
            std::string s = ".subckt " + toks[1];
            for (std::size_t i = 2u; i < toks.size(); ++i) {
                if (!toks[i].empty() && toks[i].front() == '(') {
                    for (const auto& nd : parse_node_list(toks[i])) s += " " + nd;
                } else {
                    s += " " + toks[i];
                }
            }
            out_lines.push_back(LogicalLine{l.line_no, s});
            continue;
        }
        if (t0 == "ends") {
            out_lines.push_back(LogicalLine{l.line_no, ".ends"});
            continue;
        }
        if (t0 == "model" && toks.size() >= 3u) {
            const std::string mname = toks[1];
            const std::string mtype = to_lower(toks[2]);
            auto kv = extract_kv_map(toks, 3u);
            std::string spice_type = mtype;
            std::string extra;
            if (mtype == "diode") {
                spice_type = "D";
            } else if (mtype == "bsim4" || mtype == "bsim3v3" || mtype == "mos1") {
                const std::string tp = kv.count("type") ? to_lower(kv["type"]) : "n";
                spice_type = (tp == "p" || tp == "pmos") ? "PMOS" : "NMOS";
                kv.erase("type");
                if (mtype == "bsim4") extra = " level=54";
                else if (mtype == "bsim3v3") extra = " level=49";
                else extra = " level=1";
            } else if (mtype == "bjt") {
                const std::string tp = kv.count("type") ? to_lower(kv["type"]) : "npn";
                spice_type = (tp == "pnp") ? "PNP" : "NPN";
                kv.erase("type");
            } else if (mtype == "jfet") {
                const std::string tp = kv.count("type") ? to_lower(kv["type"]) : "n";
                spice_type = (tp == "p" || tp == "pjf") ? "PJF" : "NJF";
                kv.erase("type");
            }
            std::string mline = ".model " + mname + " " + spice_type + "(" + extra;
            for (const auto& [k, v] : kv) mline += " " + k + "=" + v;
            mline += ")";
            out_lines.push_back(LogicalLine{l.line_no, mline});
            continue;
        }

        /* Analysis statements: <name> dc|ac|tran|noise ... */
        if (toks.size() >= 2u) {
            const std::string t1 = to_lower(toks[1]);
            if (t1 == "dc") {
                auto kv = extract_kv_map(toks, 2u);
                if (kv.count("dev") && kv.count("start") && kv.count("stop")) {
                    const std::string step = kv.count("step") ? kv["step"] : "0.1";
                    out_lines.push_back(LogicalLine{l.line_no, ".dc " + kv["dev"] + " " + kv["start"] + " " + kv["stop"] + " " + step});
                } else {
                    out_lines.push_back(LogicalLine{l.line_no, ".op"});
                }
                continue;
            }
            if (t1 == "ac") {
                auto kv = extract_kv_map(toks, 2u);
                const std::string start = kv.count("start") ? kv["start"] : "1";
                const std::string stop = kv.count("stop") ? kv["stop"] : "1Meg";
                if (kv.count("dec")) {
                    out_lines.push_back(LogicalLine{l.line_no, ".ac dec " + kv["dec"] + " " + start + " " + stop});
                } else {
                    const std::string lin = kv.count("lin") ? kv["lin"] : "10";
                    out_lines.push_back(LogicalLine{l.line_no, ".ac lin " + lin + " " + start + " " + stop});
                }
                continue;
            }
            if (t1 == "tran") {
                auto kv = extract_kv_map(toks, 2u);
                const std::string stop = kv.count("stop") ? kv["stop"] : "1u";
                const std::string step = kv.count("step") ? kv["step"] : (kv.count("maxstep") ? kv["maxstep"] : "10n");
                out_lines.push_back(LogicalLine{l.line_no, ".tran " + step + " " + stop});
                continue;
            }
        }

        /* Component instance: <inst> (n1 n2 ...) <master> [k=v ...] */
        if (toks.size() >= 3u && !toks[1].empty() && toks[1].front() == '(') {
            const std::string inst = toks[0];
            const auto nodes = parse_node_list(toks[1]);
            const std::string master = toks[2];
            const std::string mlow = to_lower(master);
            auto kv = extract_kv_map(toks, 3u);

            auto ensure_prefix = [](const std::string& id, char pfx) {
                if (!id.empty() && std::toupper(static_cast<unsigned char>(id[0])) == pfx) return id;
                return std::string(1u, pfx) + "_" + id;
            };

            if ((mlow == "resistor" || mlow == "res") && nodes.size() == 2u) {
                const std::string r = kv.count("r") ? kv["r"] : "1k";
                out_lines.push_back(LogicalLine{l.line_no, ensure_prefix(inst, 'R') + " " + nodes[0] + " " + nodes[1] + " " + r});
                continue;
            }
            if ((mlow == "capacitor" || mlow == "cap") && nodes.size() == 2u) {
                const std::string c = kv.count("c") ? kv["c"] : "1p";
                std::string cline = ensure_prefix(inst, 'C') + " " + nodes[0] + " " + nodes[1] + " " + c;
                if (kv.count("ic")) cline += " ic=" + kv["ic"];
                out_lines.push_back(LogicalLine{l.line_no, cline});
                continue;
            }
            if ((mlow == "inductor" || mlow == "ind") && nodes.size() == 2u) {
                const std::string lv = kv.count("l") ? kv["l"] : "1n";
                out_lines.push_back(LogicalLine{l.line_no, ensure_prefix(inst, 'L') + " " + nodes[0] + " " + nodes[1] + " " + lv});
                continue;
            }
            if ((mlow == "vsource" || mlow == "isource") && nodes.size() == 2u) {
                const char pfx = (mlow == "vsource") ? 'V' : 'I';
                std::string sline = ensure_prefix(inst, pfx) + " " + nodes[0] + " " + nodes[1];
                if (kv.count("dc")) sline += " DC " + kv["dc"];
                if (kv.count("mag")) sline += " AC " + kv["mag"];
                const std::string tp = kv.count("type") ? to_lower(kv["type"]) : "";
                if (tp == "sine") {
                    const std::string off = kv.count("sinedc") ? kv["sinedc"] : (kv.count("dc") ? kv["dc"] : "0");
                    const std::string amp = kv.count("ampl") ? kv["ampl"] : "1";
                    const std::string freq = kv.count("freq") ? kv["freq"] : "1k";
                    sline += " SIN(" + off + " " + amp + " " + freq + ")";
                } else if (tp == "pulse") {
                    const std::string v0 = kv.count("val0") ? kv["val0"] : "0";
                    const std::string v1 = kv.count("val1") ? kv["val1"] : "1";
                    const std::string td = kv.count("delay") ? kv["delay"] : "0";
                    const std::string tr = kv.count("rise") ? kv["rise"] : "1n";
                    const std::string tf = kv.count("fall") ? kv["fall"] : "1n";
                    const std::string pw = kv.count("width") ? kv["width"] : "10n";
                    const std::string per = kv.count("period") ? kv["period"] : "20n";
                    sline += " PULSE(" + v0 + " " + v1 + " " + td + " " + tr + " " + tf + " " + pw + " " + per + ")";
                }
                out_lines.push_back(LogicalLine{l.line_no, sline});
                continue;
            }
            /* Generic device/subckt instance: emit with inferred SPICE prefix (M/Q/D/X). */
            std::string line_out;
            const char p0 = static_cast<char>(std::toupper(static_cast<unsigned char>(inst[0])));
            if (p0 == 'M' || p0 == 'Q' || p0 == 'J' || p0 == 'D' || p0 == 'X') {
                line_out = inst;
            } else {
                line_out = "X_" + inst;
            }
            for (const auto& nd : nodes) line_out += " " + nd;
            line_out += " " + master;
            for (std::size_t i = 3u; i < toks.size(); ++i) line_out += " " + toks[i];
            out_lines.push_back(LogicalLine{l.line_no, line_out});
            continue;
        }

        /* Fallback: pass through SPICE-like directives/cards. */
        out_lines.push_back(l);
    }
    return Diagnostic::success();
}

}  // namespace

Diagnostic expand_step_values(const StepSpec& step, std::vector<double>& out_values) {
    out_values.clear();
    constexpr std::size_t kMaxStepPoints = 4096u;
    if (step.sweep_type == StepSweepType::List) {
        if (step.list_values.empty()) {
            return Diagnostic::error(StatusCode::InvalidArgument, ".STEP LIST is empty");
        }
        out_values = step.list_values;
        return Diagnostic::success();
    }
    if (!std::isfinite(step.start) || !std::isfinite(step.stop) || !std::isfinite(step.step_or_points)) {
        return Diagnostic::error(StatusCode::InvalidArgument, "nonfinite .STEP range");
    }
    if (step.sweep_type == StepSweepType::Linear) {
        if (step.step_or_points == 0.0) {
            return Diagnostic::error(StatusCode::InvalidArgument, ".STEP increment must be non-zero");
        }
        const double inc = (step.stop >= step.start) ? std::abs(step.step_or_points) : -std::abs(step.step_or_points);
        const double span = std::abs(step.stop - step.start);
        const std::size_t n = static_cast<std::size_t>(std::floor(span / std::abs(inc) + 1.0e-9)) + 1u;
        if (n > kMaxStepPoints) {
            return Diagnostic::error(StatusCode::ResourceExhausted, ".STEP point count exceeds limit");
        }
        out_values.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            const double v = step.start + static_cast<double>(i) * inc;
            if ((inc > 0.0 && v > step.stop + 1.0e-9 * std::abs(inc)) ||
                (inc < 0.0 && v < step.stop - 1.0e-9 * std::abs(inc))) {
                break;
            }
            out_values.push_back(v);
        }
        return Diagnostic::success();
    }
    /* Decade or Octave logarithmic step */
    if (step.start <= 0.0 || step.stop < step.start || step.step_or_points <= 0.0) {
        return Diagnostic::error(StatusCode::InvalidArgument, ".STEP DEC/OCT requires positive start <= stop and pts > 0");
    }
    const double base = (step.sweep_type == StepSweepType::Decade) ? 10.0 : 2.0;
    const double span = std::log(step.stop / step.start) / std::log(base);
    const std::size_t total = std::max<std::size_t>(1u, static_cast<std::size_t>(std::ceil(span * step.step_or_points)));
    if (total + 1u > kMaxStepPoints) {
        return Diagnostic::error(StatusCode::ResourceExhausted, ".STEP DEC/OCT point count exceeds limit");
    }
    for (std::size_t i = 0; i <= total; ++i) {
        const double v = step.start * std::pow(base, static_cast<double>(i) / step.step_or_points);
        if (v > step.stop * (1.0 + 1.0e-12)) break;
        out_values.push_back(std::min(v, step.stop));
    }
    return Diagnostic::success();
}

Diagnostic parse_spef_and_annotate(
    const std::string& spef_text,
    core::Circuit& circuit,
    SpefSummary& out_summary) {
    /*
     * IEEE 1481 SPEF parasitic RC extraction back-annotator:
     * Supports *NAME_MAP, *C_UNIT, *R_UNIT, *D_NET, *CAP (grounded & coupling), *RES, *END.
     */
    double c_scale = 1.0e-12; /* Default 1 PF */
    double r_scale = 1.0;     /* Default 1 OHM */
    std::unordered_map<std::string, std::string> name_map;

    auto resolve_name = [&](const std::string& raw) -> std::string {
        if (!raw.empty() && raw[0] == '*') {
            const std::size_t colon = raw.find(':');
            const std::string key = (colon == std::string::npos) ? raw : raw.substr(0, colon);
            const std::string suffix = (colon == std::string::npos) ? "" : raw.substr(colon);
            if (const auto it = name_map.find(key); it != name_map.end()) {
                return to_lower(it->second + suffix);
            }
        }
        return to_lower(raw);
    };

    auto resolve_spef_node = [&](const std::string& spef_nd) -> NodeId {
        const std::string full = resolve_name(spef_nd);
        if (full == "0" || full == "gnd" || full == "vss") return NodeId{0};
        /* If exact node already exists in circuit, use it; otherwise if base net before ':' exists and
         * this is tap :1 or matches existing net name, attach cleanly. */
        for (std::uint32_t i = 0; i < circuit.nodes.size(); ++i) {
            if (to_lower(circuit.nodes[i]) == full) return NodeId{i};
        }
        const std::size_t colon = full.find(':');
        if (colon != std::string::npos) {
            const std::string base = full.substr(0, colon);
            const std::string tap = full.substr(colon + 1u);
            if (tap == "0" || tap == "1") {
                for (std::uint32_t i = 0; i < circuit.nodes.size(); ++i) {
                    if (to_lower(circuit.nodes[i]) == base) return NodeId{i};
                }
            }
        }
        return circuit.get_or_add_node(full);
    };

    enum class Sec { None, NameMap, DNet, Cap, Res };
    Sec sec = Sec::None;
    std::string cur_net;
    std::size_t elem_counter = 0;

    std::istringstream iss(spef_text);
    std::string raw;
    std::size_t line_no = 0;
    while (std::getline(iss, raw)) {
        ++line_no;
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        const std::string cleaned = trim(strip_spectre_comment(raw));
        if (cleaned.empty()) continue;
        const auto toks = tokenize_spice_line(cleaned);
        if (toks.empty()) continue;
        const std::string t0 = to_lower(toks[0]);

        if (t0 == "*c_unit" && toks.size() >= 3u) {
            const double mult = std::strtod(toks[1].c_str(), nullptr);
            const std::string u = to_lower(toks[2]);
            if (u == "ff") c_scale = mult * 1.0e-15;
            else if (u == "pf") c_scale = mult * 1.0e-12;
            else if (u == "nf") c_scale = mult * 1.0e-9;
            else if (u == "uf") c_scale = mult * 1.0e-6;
            else if (u == "f") c_scale = mult;
            else return line_err(line_no, StatusCode::InvalidArgument, "unsupported SPEF *C_UNIT '" + toks[2] + "'");
            continue;
        }
        if (t0 == "*r_unit" && toks.size() >= 3u) {
            const double mult = std::strtod(toks[1].c_str(), nullptr);
            const std::string u = to_lower(toks[2]);
            if (u == "ohm") r_scale = mult;
            else if (u == "kohm") r_scale = mult * 1.0e3;
            else if (u == "mohm") r_scale = mult * 1.0e6;
            else return line_err(line_no, StatusCode::InvalidArgument, "unsupported SPEF *R_UNIT '" + toks[2] + "'");
            continue;
        }
        if (t0 == "*name_map") {
            sec = Sec::NameMap;
            continue;
        }
        if (t0 == "*d_net" && toks.size() >= 2u) {
            sec = Sec::DNet;
            cur_net = resolve_name(toks[1]);
            ++out_summary.nets_annotated;
            continue;
        }
        if (t0 == "*conn") {
            sec = Sec::DNet;
            continue;
        }
        if (t0 == "*cap") {
            sec = Sec::Cap;
            continue;
        }
        if (t0 == "*res") {
            sec = Sec::Res;
            continue;
        }
        if (t0 == "*end") {
            sec = Sec::None;
            cur_net.clear();
            continue;
        }
        if (t0.rfind("*", 0) == 0 && sec != Sec::NameMap) {
            /* Header metadata such as *SPEF, *DESIGN, *DATE, *T_UNIT, *V_UNIT, *DIVIDER, *DELIMITER. */
            continue;
        }

        if (sec == Sec::NameMap) {
            if (toks.size() >= 2u && !toks[0].empty() && toks[0][0] == '*') {
                name_map[toks[0]] = toks[1];
            }
            continue;
        }
        if (sec == Sec::Cap) {
            if (toks.size() == 3u) {
                /* Grounded parasitic capacitance: <idx> <node> <val> */
                const double val = std::strtod(toks[2].c_str(), nullptr) * c_scale;
                if (!std::isfinite(val) || val < 0.0) {
                    return line_err(line_no, StatusCode::InvalidArgument, "invalid negative/nonfinite SPEF *CAP value");
                }
                if (val > 0.0) {
                    const NodeId nd = resolve_spef_node(toks[1]);
                    if (!nd.is_ground()) {
                        circuit.elements.push_back(core::CapacitorSpec{
                            "C_spef_" + std::to_string(++elem_counter), nd, NodeId{0}, val, std::nullopt});
                        ++out_summary.capacitors_added;
                        out_summary.total_capacitance_f += val;
                    }
                }
            } else if (toks.size() >= 4u) {
                /* Coupling parasitic capacitance: <idx> <node1> <node2> <val> */
                const double val = std::strtod(toks[3].c_str(), nullptr) * c_scale;
                if (!std::isfinite(val) || val < 0.0) {
                    return line_err(line_no, StatusCode::InvalidArgument, "invalid negative/nonfinite SPEF coupling *CAP value");
                }
                if (val > 0.0) {
                    const NodeId n1 = resolve_spef_node(toks[1]);
                    const NodeId n2 = resolve_spef_node(toks[2]);
                    if (n1.value != n2.value) {
                        circuit.elements.push_back(core::CapacitorSpec{
                            "C_spef_" + std::to_string(++elem_counter), n1, n2, val, std::nullopt});
                        ++out_summary.capacitors_added;
                        out_summary.total_capacitance_f += val;
                    }
                }
            }
            continue;
        }
        if (sec == Sec::Res) {
            if (toks.size() < 4u) {
                return line_err(line_no, StatusCode::InvalidArgument, "malformed SPEF *RES entry");
            }
            const double val = std::strtod(toks[3].c_str(), nullptr) * r_scale;
            if (!std::isfinite(val) || val <= 0.0) {
                return line_err(line_no, StatusCode::InvalidArgument, "invalid nonpositive SPEF *RES value");
            }
            const NodeId n1 = resolve_spef_node(toks[1]);
            const NodeId n2 = resolve_spef_node(toks[2]);
            if (n1.value != n2.value) {
                circuit.elements.push_back(core::ResistorSpec{
                    "R_spef_" + std::to_string(++elem_counter), n1, n2, val});
                ++out_summary.resistors_added;
                out_summary.total_resistance_ohms += val;
            }
            continue;
        }
    }
    return Diagnostic::success();
}

Diagnostic parse_spice_deck(
    const std::string& netlist_text,
    ParsedDeck& out_deck,
    const ParseOptions& opts) {
    const Dialect detected = (opts.dialect == Dialect::Spectre ||
                              (opts.dialect == Dialect::Auto && looks_like_spectre(netlist_text)))
                                 ? Dialect::Spectre
                                 : ((opts.dialect == Dialect::Auto) ? Dialect::Best : opts.dialect);

    std::vector<LogicalLine> all_lines;
    std::string title;
    if (detected == Dialect::Spectre) {
        if (auto d = translate_spectre_to_spice(netlist_text, title, all_lines); !d.ok()) return d;
    } else {
        preprocess_lines(netlist_text, title, all_lines);
    }

    /* Split top-level .ALTER blocks (stopping at .END while respecting .SUBCKT/.ENDS and .CONTROL/.ENDC). */
    struct AlterBlock {
        std::string title;
        std::vector<LogicalLine> lines;
    };
    std::vector<LogicalLine> base_lines;
    std::vector<AlterBlock> alter_blocks;
    int subckt_depth = 0;
    bool in_control = false;
    bool in_alter = false;
    for (const auto& l : all_lines) {
        const auto toks = tokenize_spice_line(l.text);
        const std::string cmd = toks.empty() ? std::string{} : to_lower(toks[0]);
        if (cmd == ".control") {
            in_control = true;
        } else if (cmd == ".endc") {
            in_control = false;
        } else if (!in_control && cmd == ".subckt") {
            ++subckt_depth;
        } else if (!in_control && cmd == ".ends" && subckt_depth > 0) {
            --subckt_depth;
        } else if (!in_control && subckt_depth == 0 && cmd == ".end") {
            if (!in_alter) base_lines.push_back(l);
            break;
        } else if (!in_control && subckt_depth == 0 && cmd == ".alter") {
            in_alter = true;
            std::string atitle;
            if (l.text.size() > 6u) atitle = trim(l.text.substr(6u));
            if (atitle.empty()) atitle = "alter_" + std::to_string(alter_blocks.size() + 1u);
            alter_blocks.push_back(AlterBlock{std::move(atitle), {}});
            continue;
        }
        if (in_alter) {
            alter_blocks.back().lines.push_back(l);
        } else {
            base_lines.push_back(l);
        }
    }

    auto elaborate_one = [&](const std::vector<LogicalLine>& deck_lines,
                             const std::string& deck_title,
                             const ParseOptions& local_opts,
                             ElaboratorState& state) -> Diagnostic {
        state.parse_opts = local_opts;
        for (const auto& [k, v] : local_opts.param_overrides) {
            state.global_params[to_lower(k)] = v;
        }
        if (local_opts.temp_override_c.has_value()) {
            state.options.temperature_c = *local_opts.temp_override_c;
            state.global_params["temp"] = *local_opts.temp_override_c;
            state.global_params["temper"] = *local_opts.temp_override_c;
        } else {
            state.global_params["temp"] = state.options.temperature_c;
            state.global_params["temper"] = state.options.temperature_c;
        }
        state.circuit.name = deck_title.empty() ? "unnamed_deck" : deck_title;

        ActiveFuncsGuard func_guard(&state.user_funcs);
        PortMap empty_ports;
        ParamMap root_params = state.global_params;
        if (auto d = elaborate_lines(deck_lines, "", empty_ports, root_params, state); !d.ok()) {
            return d;
        }
        if (local_opts.temp_override_c.has_value()) {
            state.options.temperature_c = *local_opts.temp_override_c;
        }
        /* Apply .IC I(Lname)=<val> to matching InductorSpec / SaturableCoreSpec instances. */
        for (const auto& [ic_elem, ic_val] : state.options.initial_currents) {
            const std::string target_low = to_lower(ic_elem);
            for (auto& el : state.circuit.elements) {
                if (auto* ind = std::get_if<core::InductorSpec>(&el); ind != nullptr && to_lower(ind->id) == target_low) {
                    ind->ic_amps = ic_val;
                } else if (auto* sc = std::get_if<core::SaturableCoreSpec>(&el); sc != nullptr && to_lower(sc->id) == target_low) {
                    sc->ic_amps = ic_val;
                }
            }
        }
        for (const auto& spath : state.pending_spef_files) {
            namespace fs = std::filesystem;
            fs::path p(spath);
            if (p.is_relative() && !local_opts.base_dir.empty()) {
                p = fs::path(local_opts.base_dir) / p;
            }
            std::ifstream ifs(p);
            if (!ifs) {
                return Diagnostic::error(StatusCode::InvalidArgument, "cannot open .SPEF file '" + p.string() + "'");
            }
            std::ostringstream oss;
            oss << ifs.rdbuf();
            if (auto d = parse_spef_and_annotate(oss.str(), state.circuit, state.spef_summary); !d.ok()) {
                return d;
            }
        }
        /* Emit one 1-ohm shunt resistor per shared XSPICE real node so Norton drivers sum by KCL. */
        for (std::uint32_t nid : state.real_summing_nodes) {
            if (nid == 0u) continue;
            state.circuit.elements.push_back(core::ResistorSpec{
                "R__realnode_" + std::to_string(nid), NodeId{nid}, NodeId{0u}, 1.0, true, 0.0});
        }
        /* Fallback: if no dot-analysis cards exist, extract the initial un-altered analysis
         * (with `let` and `$&var` substitution) from the top-level .control ... .endc block. */
        if (state.analyses.empty() && !state.raw_control_script_lines.empty()) {
            ParamMap ctl_params = state.global_params;
            auto subst_ctl_vars = [&](const std::string& tok) -> std::string {
                std::string out;
                out.reserve(tok.size());
                for (std::size_t ci = 0u; ci < tok.size(); ++ci) {
                    if (ci + 1u < tok.size() && tok[ci] == '$' && tok[ci + 1u] == '&') {
                        std::size_t cj = ci + 2u;
                        while (cj < tok.size() && (std::isalnum(static_cast<unsigned char>(tok[cj])) || tok[cj] == '_')) {
                            ++cj;
                        }
                        const std::string vname = to_lower(tok.substr(ci + 2u, cj - (ci + 2u)));
                        if (const auto pit = ctl_params.find(vname); pit != ctl_params.end()) {
                            std::ostringstream voss;
                            voss.imbue(std::locale::classic());
                            voss << std::setprecision(15) << pit->second;
                            out += voss.str();
                            ci = cj - 1u;
                            continue;
                        }
                    }
                    out.push_back(tok[ci]);
                }
                return out;
            };
            for (const auto& cl : state.raw_control_script_lines) {
                const auto ctoks = tokenize_spice_line(cl.text);
                if (ctoks.empty()) continue;
                const std::string c0 = to_lower(ctoks[0]);
                if (c0 == "alter" || c0 == "altermod" || c0 == "reset" || c0 == "run") {
                    break;
                }
                if (c0 == "let" && ctoks.size() >= 2u) {
                    std::string rest;
                    for (std::size_t ti = 1u; ti < ctoks.size(); ++ti) {
                        if (ti > 1u) rest.push_back(' ');
                        rest += subst_ctl_vars(ctoks[ti]);
                    }
                    const std::size_t eq_p = rest.find('=');
                    if (eq_p != std::string::npos) {
                        const std::string lhs = to_lower(trim(rest.substr(0u, eq_p)));
                        const std::string rhs = trim(rest.substr(eq_p + 1u));
                        double val = 0.0;
                        if (!lhs.empty() && eval_value(cl.line_no, rhs, ctl_params, val).ok()) {
                            ctl_params[lhs] = val;
                        }
                    }
                    continue;
                }
                if (c0 == "tran" && ctoks.size() >= 2u) {
                    TranCommand tr{};
                    std::vector<double> tnums;
                    bool ok_tran = true;
                    for (std::size_t ti = 1u; ti < ctoks.size(); ++ti) {
                        const std::string tsub = subst_ctl_vars(ctoks[ti]);
                        const std::string tlow = to_lower(tsub);
                        if (tlow == "uic" || tlow == "noop" || tlow == "startup" || tlow == "steady") {
                            if (tlow == "uic" || tlow == "noop") tr.uic = true;
                            continue;
                        }
                        if (tsub.find('=') != std::string::npos) continue;
                        double v = 0.0;
                        if (!eval_value(cl.line_no, tsub, ctl_params, v).ok()) {
                            ok_tran = false;
                            break;
                        }
                        tnums.push_back(v);
                    }
                    if (ok_tran && !tnums.empty()) {
                        if (tnums.size() == 1u) {
                            tr.stop_s = tnums[0];
                            tr.step_s = std::max(1.0e-15, tnums[0] / 100.0);
                        } else {
                            tr.step_s = tnums[0];
                            tr.stop_s = tnums[1];
                            if (tnums.size() >= 4u) tr.max_step_s = tnums[3];
                        }
                        if (tr.step_s > 0.0 && tr.stop_s > 0.0) {
                            state.analyses.push_back(std::move(tr));
                            break;
                        }
                    }
                } else if (c0 == "op") {
                    state.analyses.push_back(OpCommand{});
                    break;
                }
            }
        }
        state.circuit.zero_resistance_tol_ohms = state.options.zero_resistance_tol_ohms;
        state.circuit.gshunt_siemens = state.options.gshunt_siemens;
        return state.circuit.validate(local_opts.max_unknowns);
    };

    ElaboratorState base_state{};
    if (auto d = elaborate_one(base_lines, title, opts, base_state); !d.ok()) {
        return d;
    }

    ParsedDeck result{};
    result.title = !title.empty() ? title : base_state.circuit.name;
    result.circuit = std::move(base_state.circuit);
    result.analyses = std::move(base_state.analyses);
    result.measurements = std::move(base_state.measurements);
    result.steps = std::move(base_state.steps);
    result.options = std::move(base_state.options);
    result.spef_summary = base_state.spef_summary;
    result.detected_dialect = detected;
    result.data_tables = std::move(base_state.data_tables);
    result.active_data_table = std::move(base_state.active_data_table);

    /* Elaborate each .ALTER scenario by overlaying its element/param/temp/model edits onto the base deck. */
    for (const auto& blk : alter_blocks) {
        std::vector<LogicalLine> merged;
        merged.reserve(base_lines.size() + blk.lines.size());
        for (const auto& bl : base_lines) {
            const auto btoks = tokenize_spice_line(bl.text);
            if (!btoks.empty() && to_lower(btoks[0]) == ".end") continue;
            merged.push_back(bl);
        }

        ParseOptions alter_opts = opts;
        ParamMap alter_eval_params = base_state.global_params;
        for (const auto& al : blk.lines) {
            const auto atoks = tokenize_spice_line(al.text);
            if (atoks.empty()) continue;
            const std::string a0 = to_lower(atoks[0]);
            if (a0[0] != '.') {
                /* Replace matching top-level element ID in place, or append if new. */
                bool replaced = false;
                int sdepth = 0;
                for (auto& ml : merged) {
                    const auto mtoks = tokenize_spice_line(ml.text);
                    if (mtoks.empty()) continue;
                    const std::string m0 = to_lower(mtoks[0]);
                    if (m0 == ".subckt") { ++sdepth; continue; }
                    if (m0 == ".ends" && sdepth > 0) { --sdepth; continue; }
                    if (sdepth == 0 && m0 == a0) {
                        ml = al;
                        replaced = true;
                        break;
                    }
                }
                if (!replaced) merged.push_back(al);
            } else if (a0 == ".temp") {
                /* Replace base top-level .TEMP directives with the .ALTER temperature. */
                std::vector<LogicalLine> filtered;
                filtered.reserve(merged.size() + 1u);
                for (const auto& ml : merged) {
                    const auto mtoks = tokenize_spice_line(ml.text);
                    if (!mtoks.empty() && to_lower(mtoks[0]) == ".temp") continue;
                    filtered.push_back(ml);
                }
                filtered.push_back(al);
                merged = std::move(filtered);
            } else if (a0 == ".param" || a0 == ".csparam") {
                /* Evaluate param overrides so dependent base .PARAM expressions also update cleanly. */
                ParamMap delta_params = alter_eval_params;
                if (parse_param_assignments(al.line_no, atoks, 1u, delta_params).ok()) {
                    for (std::size_t ti = 1u; ti < atoks.size(); ++ti) {
                        const std::size_t eq = atoks[ti].find('=');
                        if (eq == std::string::npos) continue;
                        const std::string pk = to_lower(atoks[ti].substr(0, eq));
                        if (const auto pit = delta_params.find(pk); pit != delta_params.end()) {
                            alter_opts.param_overrides[pk] = pit->second;
                            alter_eval_params[pk] = pit->second;
                        }
                    }
                }
                merged.push_back(al);
            } else {
                merged.push_back(al);
            }
        }

        ElaboratorState alter_state{};
        if (auto d = elaborate_one(merged, blk.title, alter_opts, alter_state); !d.ok()) {
            return d;
        }
        AlterDeck ad{};
        ad.title = blk.title;
        ad.circuit = std::move(alter_state.circuit);
        ad.analyses = std::move(alter_state.analyses);
        ad.measurements = std::move(alter_state.measurements);
        ad.steps = std::move(alter_state.steps);
        ad.options = std::move(alter_state.options);
        ad.data_tables = std::move(alter_state.data_tables);
        ad.active_data_table = std::move(alter_state.active_data_table);
        result.alter_decks.push_back(std::move(ad));
    }

    out_deck = std::move(result);
    return Diagnostic::success();
}

}  // namespace spice::parser
