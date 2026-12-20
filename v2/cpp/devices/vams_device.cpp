#include "devices/vams_device.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace spice::devices {

namespace {

using core::Diagnostic;
using core::StatusCode;
using core::UnknownId;
using dae::AnalysisMode;
using dae::Device;
using dae::DeviceDescriptor;
using dae::EvalContext;
using dae::StampTarget;

/* ==================== Utilities ==================== */

std::string to_lower_str(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool read_text_file(const std::filesystem::path& path, std::string& out_text) {
    std::ifstream ifs(path);
    if (!ifs) return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    out_text = oss.str();
    return true;
}

double parse_time_unit_token(std::string_view tok) {
    std::size_t i = 0u;
    while (i < tok.size() && std::isdigit(static_cast<unsigned char>(tok[i]))) ++i;
    if (i == 0u) return 1.0;
    const double mult = std::stod(std::string(tok.substr(0u, i)));
    std::string unit = to_lower_str(std::string(tok.substr(i)));
    while (!unit.empty() && std::isspace(static_cast<unsigned char>(unit.back()))) unit.pop_back();
    if (unit == "s") return mult;
    if (unit == "ms") return mult * 1.0e-3;
    if (unit == "us") return mult * 1.0e-6;
    if (unit == "ns") return mult * 1.0e-9;
    if (unit == "ps") return mult * 1.0e-12;
    if (unit == "fs") return mult * 1.0e-15;
    return 1.0;
}

/* Strip // and block comments while preserving quoted strings, expand `include, and parse `timescale. */
Diagnostic preprocess_vams_file(
    const std::filesystem::path& path,
    std::string& out_text,
    double& out_time_unit_s,
    int depth = 0) {
    if (depth > 16) {
        return Diagnostic::error(StatusCode::ResourceExhausted, "VAMS `include nesting depth exceeded");
    }
    std::string raw;
    if (!read_text_file(path, raw)) {
        return Diagnostic::error(StatusCode::InvalidArgument, "failed to read VAMS file '" + path.string() + "'");
    }

    /* Strip comments first so commented-out `include directives are ignored. */
    std::string nocom;
    nocom.reserve(raw.size());
    bool in_str = false;
    for (std::size_t i = 0u; i < raw.size(); ++i) {
        const char c = raw[i];
        if (in_str) {
            nocom.push_back(c);
            if (c == '\\' && i + 1u < raw.size()) {
                nocom.push_back(raw[++i]);
            } else if (c == '"') {
                in_str = false;
            }
            continue;
        }
        if (c == '"') {
            in_str = true;
            nocom.push_back(c);
            continue;
        }
        if (c == '/' && i + 1u < raw.size() && raw[i + 1u] == '/') {
            while (i < raw.size() && raw[i] != '\n') ++i;
            if (i < raw.size()) nocom.push_back('\n');
            continue;
        }
        if (c == '/' && i + 1u < raw.size() && raw[i + 1u] == '*') {
            i += 2u;
            while (i + 1u < raw.size() && !(raw[i] == '*' && raw[i + 1u] == '/')) {
                if (raw[i] == '\n') nocom.push_back('\n');
                ++i;
            }
            ++i;
            continue;
        }
        nocom.push_back(c);
    }

    const std::filesystem::path dir = path.parent_path();
    std::istringstream iss(nocom);
    std::string line;
    std::ostringstream out;
    while (std::getline(iss, line)) {
        std::size_t p = 0u;
        while (p < line.size() && std::isspace(static_cast<unsigned char>(line[p]))) ++p;
        if (p < line.size() && line[p] == '`') {
            std::size_t e = p + 1u;
            while (e < line.size() && (std::isalnum(static_cast<unsigned char>(line[e])) || line[e] == '_')) ++e;
            const std::string dir_name = to_lower_str(line.substr(p + 1u, e - (p + 1u)));
            if (dir_name == "timescale") {
                std::string rest = line.substr(e);
                const std::size_t slash = rest.find('/');
                if (slash != std::string::npos) {
                    std::string unit_part = rest.substr(0u, slash);
                    std::size_t s = 0u;
                    while (s < unit_part.size() && std::isspace(static_cast<unsigned char>(unit_part[s]))) ++s;
                    out_time_unit_s = parse_time_unit_token(std::string_view(unit_part).substr(s));
                }
                continue;
            }
            if (dir_name == "include") {
                const std::size_t q1 = line.find('"', e);
                const std::size_t q2 = (q1 == std::string::npos) ? std::string::npos : line.find('"', q1 + 1u);
                if (q1 == std::string::npos || q2 == std::string::npos) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "malformed VAMS `include directive");
                }
                const std::string rel = line.substr(q1 + 1u, q2 - q1 - 1u);
                std::filesystem::path inc = dir / rel;
                std::error_code ec;
                if (!std::filesystem::exists(inc, ec)) {
                    const std::filesystem::path alt = dir / "include" / rel;
                    if (std::filesystem::exists(alt, ec)) inc = alt;
                }
                if (!std::filesystem::exists(inc, ec)) {
                    const std::string base = to_lower_str(std::filesystem::path(rel).filename().string());
                    if (base == "disciplines.vams" || base == "discipline.h") {
                        continue; /* Built-in electrical/voltage/current disciplines are predeclared. */
                    }
                    if (base == "constants.vams" || base == "constants.h") {
                        continue; /* Built-in physical constants are predeclared in EvalEnv. */
                    }
                }
                std::string inc_text;
                double inc_ts = out_time_unit_s;
                if (auto d = preprocess_vams_file(inc, inc_text, inc_ts, depth + 1); !d.ok()) {
                    return d;
                }
                out << inc_text << "\n";
                continue;
            }
            /* Skip unsupported preprocessor directives cleanly. */
            continue;
        }
        auto expand_const_macros = [](std::string s) {
            auto replace_all = [&](std::string_view from, std::string_view to) {
                std::size_t pos = 0u;
                while ((pos = s.find(from, pos)) != std::string::npos) {
                    s.replace(pos, from.size(), to);
                    pos += to.size();
                }
            };
            replace_all("`P_K", "1.380649e-23");
            replace_all("`P_Q", "1.602176634e-19");
            replace_all("`M_TWO_PI", "6.28318530717958647692");
            replace_all("`M_PI", "3.14159265358979323846");
            replace_all("`P_CELSIUS0", "273.15");
            return s;
        };
        out << expand_const_macros(line) << "\n";
    }
    out_text = out.str();
    return Diagnostic::success();
}

/* ==================== Lexer ==================== */

enum class TokKind : std::uint8_t {
    Eof,
    Ident,
    SysIdent,
    Number,
    SizedLit,
    String,
    Op,
    Punct
};

struct Token {
    TokKind kind{TokKind::Eof};
    std::string text;
    double real_val{0.0};
    std::uint64_t int_val{0u};
    std::uint32_t width{32u};
    bool is_real{false};
    bool is_highz{false};
};

double spice_suffix_mult(char ch) noexcept {
    switch (ch) {
        case 'T': case 't': return 1.0e12;
        case 'G': case 'g': return 1.0e9;
        case 'M': return 1.0e6;
        case 'K': case 'k': return 1.0e3;
        case 'm': return 1.0e-3;
        case 'u': case 'U': return 1.0e-6;
        case 'n': case 'N': return 1.0e-9;
        case 'p': case 'P': return 1.0e-12;
        case 'f': case 'F': return 1.0e-15;
        case 'a': case 'A': return 1.0e-18;
        default: return 0.0;
    }
}

Diagnostic tokenize_vams(const std::string& src, std::vector<Token>& out_tokens) {
    out_tokens.clear();
    const std::size_t n = src.size();
    std::size_t i = 0u;
    while (i < n) {
        const char c = src[i];
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++i;
            continue;
        }
        if (c == '\'' && i + 1u < n && src[i + 1u] == '{') {
            out_tokens.push_back(Token{TokKind::Punct, "'{", 0.0, 0u, 0u, false, false});
            i += 2u;
            continue;
        }
        if (c == '"') {
            ++i;
            std::string s;
            while (i < n && src[i] != '"') {
                if (src[i] == '\\' && i + 1u < n) {
                    const char esc = src[++i];
                    if (esc == 'n') s.push_back('\n');
                    else if (esc == 't') s.push_back('\t');
                    else s.push_back(esc);
                } else {
                    s.push_back(src[i]);
                }
                ++i;
            }
            if (i >= n) {
                return Diagnostic::error(StatusCode::InvalidArgument, "unterminated string literal in VAMS");
            }
            ++i;
            Token tk{};
            tk.kind = TokKind::String;
            tk.text = std::move(s);
            out_tokens.push_back(std::move(tk));
            continue;
        }
        if (c == '$' && i + 1u < n && (std::isalpha(static_cast<unsigned char>(src[i + 1u])) || src[i + 1u] == '_')) {
            const std::size_t start = i++;
            while (i < n && (std::isalnum(static_cast<unsigned char>(src[i])) || src[i] == '_')) ++i;
            Token tk{};
            tk.kind = TokKind::SysIdent;
            tk.text = src.substr(start, i - start);
            out_tokens.push_back(std::move(tk));
            continue;
        }
        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
            const std::size_t start = i++;
            while (i < n && (std::isalnum(static_cast<unsigned char>(src[i])) || src[i] == '_' || src[i] == '$')) ++i;
            Token tk{};
            tk.kind = TokKind::Ident;
            tk.text = src.substr(start, i - start);
            out_tokens.push_back(std::move(tk));
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) ||
            (c == '.' && i + 1u < n && std::isdigit(static_cast<unsigned char>(src[i + 1u])))) {
            const std::size_t start = i;
            bool is_int_prefix = std::isdigit(static_cast<unsigned char>(c));
            while (i < n && std::isdigit(static_cast<unsigned char>(src[i]))) ++i;

            /* Check sized Verilog literal: <width>'[s|S](b|o|d|h)<digits> (incl. z/x/?) */
            if (is_int_prefix && i < n && src[i] == '\'') {
                const std::uint32_t w = static_cast<std::uint32_t>(std::min<std::uint64_t>(
                    64u, std::max<std::uint64_t>(1u, std::stoull(src.substr(start, i - start)))));
                ++i;
                if (i < n && (src[i] == 's' || src[i] == 'S')) ++i;
                if (i >= n) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "malformed sized literal in VAMS");
                }
                const char base_ch = static_cast<char>(std::tolower(static_cast<unsigned char>(src[i++])));
                int base = 10;
                if (base_ch == 'b') base = 2;
                else if (base_ch == 'o') base = 8;
                else if (base_ch == 'd') base = 10;
                else if (base_ch == 'h') base = 16;
                else {
                    return Diagnostic::error(StatusCode::InvalidArgument, "unsupported radix in VAMS sized literal");
                }
                std::string digits;
                bool all_z = true;
                while (i < n && (std::isxdigit(static_cast<unsigned char>(src[i])) || src[i] == '_' ||
                                 src[i] == 'z' || src[i] == 'Z' || src[i] == 'x' || src[i] == 'X' || src[i] == '?')) {
                    if (src[i] != '_') {
                        if (src[i] != 'z' && src[i] != 'Z') all_z = false;
                        digits.push_back(src[i]);
                    }
                    ++i;
                }
                std::uint64_t val = 0u;
                for (char dc : digits) {
                    const int d = (dc >= '0' && dc <= '9') ? (dc - '0')
                                  : (dc >= 'a' && dc <= 'f') ? (10 + dc - 'a')
                                  : (dc >= 'A' && dc <= 'F') ? (10 + dc - 'A') : 0;
                    val = val * static_cast<std::uint64_t>(base) + static_cast<std::uint64_t>(d);
                }
                if (w < 64u) val &= ((std::uint64_t{1} << w) - 1u);
                Token tk{};
                tk.kind = TokKind::SizedLit;
                tk.text = src.substr(start, i - start);
                tk.int_val = val;
                tk.real_val = static_cast<double>(val);
                tk.width = w;
                tk.is_real = false;
                tk.is_highz = !digits.empty() && all_z;
                out_tokens.push_back(std::move(tk));
                continue;
            }

            bool has_frac_or_exp = false;
            if (i < n && src[i] == '.') {
                has_frac_or_exp = true;
                ++i;
                while (i < n && std::isdigit(static_cast<unsigned char>(src[i]))) ++i;
            }
            if (i < n && (src[i] == 'e' || src[i] == 'E')) {
                const std::size_t exp_pos = i;
                std::size_t j = i + 1u;
                if (j < n && (src[j] == '+' || src[j] == '-')) ++j;
                if (j < n && std::isdigit(static_cast<unsigned char>(src[j]))) {
                    has_frac_or_exp = true;
                    while (j < n && std::isdigit(static_cast<unsigned char>(src[j]))) ++j;
                    i = j;
                } else {
                    i = exp_pos;
                }
            }
            const double base_val = std::stod(src.substr(start, i - start));
            double mult = 1.0;
            bool has_suffix = false;
            if (i < n && std::isalpha(static_cast<unsigned char>(src[i]))) {
                const double m = spice_suffix_mult(src[i]);
                if (m > 0.0 && (i + 1u >= n || (!std::isalnum(static_cast<unsigned char>(src[i + 1u])) && src[i + 1u] != '_'))) {
                    mult = m;
                    has_suffix = true;
                    ++i;
                }
            }
            Token tk{};
            tk.kind = TokKind::Number;
            tk.text = src.substr(start, i - start);
            tk.real_val = base_val * mult;
            tk.is_real = has_frac_or_exp || has_suffix;
            tk.int_val = tk.is_real ? static_cast<std::uint64_t>(std::llround(tk.real_val))
                                    : static_cast<std::uint64_t>(std::max(0.0, tk.real_val));
            tk.width = 32u;
            out_tokens.push_back(std::move(tk));
            continue;
        }

        /* Multi-character operators */
        if (i + 2u < n) {
            const std::string t3 = src.substr(i, 3u);
            if (t3 == "===" || t3 == "!==") {
                out_tokens.push_back(Token{TokKind::Op, t3.substr(0u, 2u), 0.0, 0u, 0u, false, false});
                i += 3u;
                continue;
            }
        }
        if (i + 1u < n) {
            const std::string t2 = src.substr(i, 2u);
            if (t2 == "<+" || t2 == "<=" || t2 == ">=" || t2 == "==" || t2 == "!=" ||
                t2 == "<<" || t2 == ">>" || t2 == "&&" || t2 == "||") {
                out_tokens.push_back(Token{TokKind::Op, t2, 0.0, 0u, 0u, false, false});
                i += 2u;
                continue;
            }
        }
        const std::string t1(1u, c);
        if (std::string("()[]{},;:@#").find(c) != std::string::npos) {
            out_tokens.push_back(Token{TokKind::Punct, t1, 0.0, 0u, 0u, false, false});
        } else {
            out_tokens.push_back(Token{TokKind::Op, t1, 0.0, 0u, 0u, false, false});
        }
        ++i;
    }
    out_tokens.push_back(Token{TokKind::Eof, "", 0.0, 0u, 0u, false, false});
    return Diagnostic::success();
}

/* ==================== AST ==================== */

struct Expr {
    enum class Kind {
        Num,
        Sized,
        Str,
        Ident,
        BitSelect,
        PartSelect,
        Concat,
        ArrayLit,
        Unary,
        Binary,
        Ternary,
        Voltage,
        AbsTime,
        LastCrossing,
        Call
    };
    Kind kind{Kind::Num};
    std::string text;
    std::string text2;
    double rval{0.0};
    std::uint64_t uval{0u};
    std::uint32_t width{32u};
    bool is_real{false};
    bool is_highz{false};
    int dir{0};
    int call_site_id{-1};
    std::vector<std::unique_ptr<Expr>> args;
};

struct EventAtom {
    enum class Kind { InitialStep, Timer, Cross, AbsDelta, SignalEdge, VarChange };
    Kind kind{Kind::InitialStep};
    std::string name;
    bool posedge{false};
    bool negedge{false};
    std::unique_ptr<Expr> arg0;
    std::unique_ptr<Expr> arg1;
    std::unique_ptr<Expr> arg2;
    int cross_site_id{-1};
    int absdelta_site_id{-1};
};

struct Stmt {
    enum class Kind {
        Block,
        Delay,
        AssignBlocking,
        AssignNba,
        ContribV,
        ContribI,
        If,
        Case,
        For,
        While,
        Forever,
        EventCtrl,
        SysTask,
        TaskCall
    };
    Kind kind{Kind::Block};
    std::string lhs;
    std::string lhs2;
    std::vector<std::string> lhs_concat;
    std::unique_ptr<Expr> lhs_bit_expr;
    double delay_val{0.0};
    bool has_delay{false};
    bool has_event_nba{false};
    bool is_wildcard_event{false};
    std::string nba_event_sig;
    bool nba_posedge{false};
    bool nba_negedge{false};
    std::unique_ptr<Expr> expr;
    std::unique_ptr<Expr> delay_expr;
    std::unique_ptr<Stmt> for_init;
    std::unique_ptr<Stmt> for_step;
    std::vector<std::unique_ptr<Stmt>> body;
    std::vector<std::unique_ptr<Stmt>> else_body;
    std::vector<std::pair<std::vector<std::unique_ptr<Expr>>, std::unique_ptr<Stmt>>> case_items;
    std::unique_ptr<Stmt> default_stmt;
    std::vector<EventAtom> events;
    std::vector<std::unique_ptr<Expr>> task_args;
    std::string task_name;
};

struct TaskDef {
    std::string name;
    std::vector<std::string> param_names;
    std::unique_ptr<Stmt> body;
};

struct PortDecl {
    std::string name;
    int msb{0};
    int lsb{0};
    bool is_vector{false};
    bool is_output{false};
    bool is_input{false};
    bool is_electrical{false};
    bool is_wreal{false};
    bool is_voltage_driven{false};
};

struct VarDecl {
    std::string name;
    enum class Type { Integer, Real, Reg, Wire, ParamInt, ParamReal, ParamStr };
    Type type{Type::Real};
    std::uint32_t width{32u};
    bool is_array{false};
    int arr_lo{0};
    int arr_hi{0};
    std::unique_ptr<Expr> init_expr;
    std::string init_str;
};

struct CrossSiteDef {
    std::unique_ptr<Expr> expr;
    int dir{0};
};

struct TimerSiteDef {
    double start_s{0.0};
    double period_s{0.0};
    double tol_s{0.0};
    std::unique_ptr<Expr> start_expr;
    std::unique_ptr<Expr> period_expr;
    std::unique_ptr<Expr> tol_expr;
};

struct AssignStmt {
    std::string lhs;
    std::unique_ptr<Expr> rhs;
};

struct FlatPortBit {
    std::string base_name;
    int bit_index{-1}; /* -1 for scalar */
    std::size_t flat_idx{0u};
    bool is_output{false};
    bool is_electrical{false};
    bool is_wreal{false};
};

struct VamsModuleDef {
    std::string name;
    std::string file_path;
    double time_unit_s{1.0};
    std::vector<PortDecl> ports;
    std::vector<FlatPortBit> flat_ports;
    std::vector<std::string> internal_elec;
    std::unordered_map<std::string, VarDecl> vars;
    std::vector<std::string> var_order;
    std::unordered_map<std::string, TaskDef> tasks;
    std::vector<AssignStmt> assigns;
    std::vector<std::unique_ptr<Stmt>> initials;
    std::vector<std::unique_ptr<Stmt>> always_blocks;
    std::vector<std::unique_ptr<Stmt>> analogs;
    std::vector<CrossSiteDef> cross_sites;
    std::vector<TimerSiteDef> timer_sites;
    std::size_t analog_op_count{0u};
    std::size_t absdelta_count{0u};
    bool has_periodic_always{false};
    /* Branch slot definitions: either electrical V(p,n) contribution or digital/wreal output bit. */
    struct BranchDef {
        std::size_t port_p{0u};
        std::optional<std::size_t> port_n;
        bool is_digital_out{false};
        std::string key;
    };
    std::vector<BranchDef> branches;
    std::unordered_map<std::string, std::size_t> branch_by_key;
    std::vector<std::size_t> voltage_input_ports;
};

/* ==================== Parser ==================== */

class VamsParser {
public:
    explicit VamsParser(const std::vector<Token>& toks) : toks_(toks) {}

    Diagnostic parse_module(const std::string& want_module, VamsModuleDef& out_mod) {
        while (!at_eof()) {
            if (cur().kind == TokKind::Ident && to_lower_str(cur().text) == "module") {
                advance();
                if (cur().kind != TokKind::Ident) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "expected module name in VAMS file");
                }
                const std::string mod_name = advance().text;
                const bool match = want_module.empty() || to_lower_str(mod_name) == to_lower_str(want_module);
                if (!match) {
                    while (!at_eof() && !(cur().kind == TokKind::Ident && to_lower_str(cur().text) == "endmodule")) {
                        advance();
                    }
                    if (!at_eof()) advance();
                    continue;
                }
                VamsModuleDef mod{};
                mod.name = mod_name;
                cur_mod_ = &mod;
                if (auto d = parse_module_body(mod); !d.ok()) { cur_mod_ = nullptr; return d; }
                cur_mod_ = nullptr;
                out_mod = std::move(mod);
                return Diagnostic::success();
            }
            advance();
        }
        return Diagnostic::error(StatusCode::InvalidArgument, "VAMS module '" + want_module + "' not found");
    }

private:
    const Token& cur() const noexcept { return toks_[pos_]; }
    const Token& peek(std::size_t k = 1u) const noexcept {
        return (pos_ + k < toks_.size()) ? toks_[pos_ + k] : toks_.back();
    }
    bool at_eof() const noexcept { return cur().kind == TokKind::Eof; }
    const Token& advance() noexcept {
        const Token& t = toks_[pos_];
        if (pos_ + 1u < toks_.size()) ++pos_;
        return t;
    }
    bool eat(std::string_view text) {
        if (cur().text == text) {
            advance();
            return true;
        }
        return false;
    }
    bool eat_kw(std::string_view kw) {
        if (cur().kind == TokKind::Ident && to_lower_str(cur().text) == kw) {
            advance();
            return true;
        }
        return false;
    }
    Diagnostic expect(std::string_view text) {
        if (!eat(text)) {
            return Diagnostic::error(StatusCode::InvalidArgument,
                                     "VAMS parse error: expected '" + std::string(text) + "', got '" + cur().text + "'");
        }
        return Diagnostic::success();
    }

    bool parse_range(int& out_msb, int& out_lsb) {
        if (!eat("[")) return false;
        std::unique_ptr<Expr> e1, e2;
        if (!parse_expr(e1).ok()) return false;
        if (!eat(":")) return false;
        if (!parse_expr(e2).ok()) return false;
        if (!eat("]")) return false;
        out_msb = static_cast<int>(std::llround(e1->rval));
        out_lsb = static_cast<int>(std::llround(e2->rval));
        return true;
    }

    PortDecl& get_or_add_port(VamsModuleDef& mod, const std::string& name) {
        for (auto& p : mod.ports) {
            if (p.name == name) return p;
        }
        PortDecl pd{};
        pd.name = name;
        mod.ports.push_back(std::move(pd));
        return mod.ports.back();
    }

    Diagnostic parse_module_body(VamsModuleDef& mod) {
        std::unordered_set<std::string> header_ports;
        bool has_header_list = false;
        if (eat("(")) {
            has_header_list = true;
            while (!at_eof() && cur().text != ")") {
                bool is_in = false, is_out = false, is_inout = false, is_elec = false, is_wreal = false;
                bool is_vec = false;
                int msb = 0, lsb = 0;
                bool saw_dir = false;
                while (cur().kind == TokKind::Ident) {
                    const std::string kw = to_lower_str(cur().text);
                    if (kw == "input") { is_in = true; saw_dir = true; advance(); }
                    else if (kw == "output") { is_out = true; saw_dir = true; advance(); }
                    else if (kw == "inout") { is_in = is_out = is_inout = true; saw_dir = true; advance(); }
                    else if (kw == "electrical") { is_elec = true; saw_dir = true; advance(); }
                    else if (kw == "wreal") { is_wreal = true; is_elec = true; saw_dir = true; advance(); }
                    else if (kw == "wire" || kw == "reg") { advance(); }
                    else break;
                }
                if (cur().text == "[") {
                    if (!parse_range(msb, lsb)) {
                        return Diagnostic::error(StatusCode::InvalidArgument, "invalid port vector range in VAMS");
                    }
                    is_vec = true;
                }
                if (cur().kind != TokKind::Ident) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "expected port identifier in VAMS");
                }
                const std::string pname = advance().text;
                header_ports.insert(to_lower_str(pname));
                PortDecl& pd = get_or_add_port(mod, pname);
                if (saw_dir) {
                    pd.is_input = pd.is_input || is_in;
                    pd.is_output = pd.is_output || (is_out && !is_inout);
                    pd.is_electrical = pd.is_electrical || is_elec;
                    pd.is_wreal = pd.is_wreal || is_wreal;
                }
                if (is_vec) {
                    pd.is_vector = true;
                    pd.msb = msb;
                    pd.lsb = lsb;
                }
                if (!eat(",")) break;
            }
            if (auto d = expect(")"); !d.ok()) return d;
        }
        if (auto d = expect(";"); !d.ok()) return d;

        while (!at_eof() && !(cur().kind == TokKind::Ident && to_lower_str(cur().text) == "endmodule")) {
            if (cur().kind == TokKind::Ident) {
                const std::string kw = to_lower_str(cur().text);
                if (kw == "input" || kw == "output" || kw == "inout" || kw == "electrical" || kw == "wreal") {
                    advance();
                    bool is_vec = false;
                    int msb = 0, lsb = 0;
                    if (cur().text == "[") {
                        if (!parse_range(msb, lsb)) {
                            return Diagnostic::error(StatusCode::InvalidArgument, "invalid range in VAMS port decl");
                        }
                        is_vec = true;
                    }
                    while (!at_eof() && cur().text != ";") {
                        if (cur().kind != TokKind::Ident) break;
                        const std::string dname = advance().text;
                        const std::string dlow = to_lower_str(dname);
                        if (kw == "electrical" && has_header_list && !header_ports.contains(dlow)) {
                            if (std::find(mod.internal_elec.begin(), mod.internal_elec.end(), dname) == mod.internal_elec.end()) {
                                mod.internal_elec.push_back(dname);
                            }
                        } else if (kw == "wreal" && has_header_list && !header_ports.contains(dlow)) {
                            VarDecl vd{};
                            vd.name = dname;
                            vd.type = VarDecl::Type::Real;
                            vd.width = 64u;
                            if (!mod.vars.contains(dlow)) mod.var_order.push_back(dlow);
                            mod.vars[dlow] = std::move(vd);
                        } else {
                            PortDecl& pd = get_or_add_port(mod, dname);
                            if (kw == "input") pd.is_input = true;
                            else if (kw == "output") pd.is_output = true;
                            else if (kw == "electrical") pd.is_electrical = true;
                            else if (kw == "wreal") { pd.is_electrical = true; pd.is_wreal = true; }
                            if (is_vec) { pd.is_vector = true; pd.msb = msb; pd.lsb = lsb; }
                        }
                        if (!eat(",")) break;
                    }
                    if (auto d = expect(";"); !d.ok()) return d;
                    continue;
                }
                if (kw == "parameter") {
                    advance();
                    VarDecl::Type ptype = VarDecl::Type::ParamReal;
                    if (cur().kind == TokKind::Ident) {
                        const std::string tk = to_lower_str(cur().text);
                        if (tk == "integer") { ptype = VarDecl::Type::ParamInt; advance(); }
                        else if (tk == "real") { ptype = VarDecl::Type::ParamReal; advance(); }
                        else if (tk == "string") { ptype = VarDecl::Type::ParamStr; advance(); }
                    }
                    while (!at_eof() && cur().text != ";") {
                        if (cur().kind != TokKind::Ident) {
                            return Diagnostic::error(StatusCode::InvalidArgument, "expected parameter name in VAMS");
                        }
                        VarDecl vd{};
                        vd.name = advance().text;
                        vd.type = ptype;
                        if (eat("=")) {
                            if (ptype == VarDecl::Type::ParamStr && cur().kind == TokKind::String) {
                                vd.init_str = advance().text;
                            } else {
                                if (auto d = parse_expr(vd.init_expr); !d.ok()) return d;
                            }
                        }
                        const std::string key = to_lower_str(vd.name);
                        if (!mod.vars.contains(key)) mod.var_order.push_back(key);
                        mod.vars[key] = std::move(vd);
                        if (!eat(",")) break;
                    }
                    if (auto d = expect(";"); !d.ok()) return d;
                    continue;
                }
                if (kw == "integer" || kw == "real" || kw == "reg" || kw == "wire") {
                    advance();
                    std::uint32_t width = (kw == "reg" || kw == "wire") ? 1u : 32u;
                    if (cur().text == "[") {
                        int msb = 0, lsb = 0;
                        if (!parse_range(msb, lsb)) {
                            return Diagnostic::error(StatusCode::InvalidArgument, "invalid range in VAMS var decl");
                        }
                        width = static_cast<std::uint32_t>(std::abs(msb - lsb) + 1);
                    }
                    while (!at_eof() && cur().text != ";") {
                        if (cur().kind != TokKind::Ident) {
                            return Diagnostic::error(StatusCode::InvalidArgument, "expected variable name in VAMS");
                        }
                        VarDecl vd{};
                        vd.name = advance().text;
                        vd.width = width;
                        if (cur().text == "[") {
                            int r0 = 0, r1 = 0;
                            if (!parse_range(r0, r1)) {
                                return Diagnostic::error(StatusCode::InvalidArgument, "invalid array range in VAMS var decl");
                            }
                            vd.is_array = true;
                            vd.arr_lo = std::min(r0, r1);
                            vd.arr_hi = std::max(r0, r1);
                        }
                        if (kw == "integer") vd.type = VarDecl::Type::Integer;
                        else if (kw == "real") vd.type = VarDecl::Type::Real;
                        else if (kw == "reg") vd.type = VarDecl::Type::Reg;
                        else vd.type = VarDecl::Type::Wire;
                        if (eat("=")) {
                            if (auto d = parse_expr(vd.init_expr); !d.ok()) return d;
                        }
                        const std::string key = to_lower_str(vd.name);
                        if (!mod.vars.contains(key)) mod.var_order.push_back(key);
                        mod.vars[key] = std::move(vd);
                        if (!eat(",")) break;
                    }
                    if (auto d = expect(";"); !d.ok()) return d;
                    continue;
                }
                if (kw == "assign") {
                    advance();
                    if (cur().kind != TokKind::Ident) {
                        return Diagnostic::error(StatusCode::InvalidArgument, "expected lhs in VAMS assign");
                    }
                    AssignStmt as{};
                    as.lhs = advance().text;
                    if (auto d = expect("="); !d.ok()) return d;
                    if (auto d = parse_expr(as.rhs); !d.ok()) return d;
                    if (auto d = expect(";"); !d.ok()) return d;
                    mod.assigns.push_back(std::move(as));
                    continue;
                }
                if (kw == "and" || kw == "nand" || kw == "or" || kw == "nor" ||
                    kw == "xor" || kw == "xnor" || kw == "not" || kw == "buf") {
                    advance();
                    if (cur().kind == TokKind::Ident && peek().text == "(") advance(); /* optional instance name */
                    if (auto d = expect("("); !d.ok()) return d;
                    std::vector<std::unique_ptr<Expr>> gargs;
                    while (!at_eof() && cur().text != ")") {
                        std::unique_ptr<Expr> ae;
                        if (auto d = parse_expr(ae); !d.ok()) return d;
                        gargs.push_back(std::move(ae));
                        if (!eat(",")) break;
                    }
                    if (auto d = expect(")"); !d.ok()) return d;
                    if (auto d = expect(";"); !d.ok()) return d;
                    if (gargs.size() >= 2u && gargs[0]->kind == Expr::Kind::Ident) {
                        AssignStmt as{};
                        as.lhs = gargs[0]->text;
                        std::unique_ptr<Expr> rhs;
                        if (kw == "buf") {
                            rhs = std::move(gargs[1]);
                        } else if (kw == "not") {
                            rhs = std::make_unique<Expr>();
                            rhs->kind = Expr::Kind::Unary;
                            rhs->text = "~";
                            rhs->args.push_back(std::move(gargs[1]));
                        } else {
                            const bool inv = (kw == "nand" || kw == "nor" || kw == "xnor");
                            const std::string op = (kw == "and" || kw == "nand") ? "&"
                                                 : (kw == "or" || kw == "nor") ? "|" : "^";
                            rhs = std::move(gargs[1]);
                            for (std::size_t gi = 2u; gi < gargs.size(); ++gi) {
                                auto b = std::make_unique<Expr>();
                                b->kind = Expr::Kind::Binary;
                                b->text = op;
                                b->args.push_back(std::move(rhs));
                                b->args.push_back(std::move(gargs[gi]));
                                rhs = std::move(b);
                            }
                            if (inv) {
                                auto u = std::make_unique<Expr>();
                                u->kind = Expr::Kind::Unary;
                                u->text = "~";
                                u->args.push_back(std::move(rhs));
                                rhs = std::move(u);
                            }
                        }
                        as.rhs = std::move(rhs);
                        mod.assigns.push_back(std::move(as));
                    }
                    continue;
                }
                if (kw == "initial") {
                    advance();
                    std::unique_ptr<Stmt> st;
                    if (auto d = parse_stmt(mod, st, false); !d.ok()) return d;
                    mod.initials.push_back(std::move(st));
                    continue;
                }
                if (kw == "always") {
                    advance();
                    std::unique_ptr<Stmt> st;
                    if (auto d = parse_stmt(mod, st, false); !d.ok()) return d;
                    if (st && st->kind != Stmt::Kind::EventCtrl) {
                        mod.has_periodic_always = true;
                    }
                    mod.always_blocks.push_back(std::move(st));
                    continue;
                }
                if (kw == "analog") {
                    advance();
                    std::unique_ptr<Stmt> st;
                    if (auto d = parse_stmt(mod, st, true); !d.ok()) return d;
                    mod.analogs.push_back(std::move(st));
                    continue;
                }
                if (kw == "task") {
                    advance();
                    eat_kw("automatic");
                    if (cur().kind != TokKind::Ident) {
                        return Diagnostic::error(StatusCode::InvalidArgument, "expected task name in VAMS");
                    }
                    TaskDef td{};
                    td.name = advance().text;
                    auto ensure_task_var = [&](const std::string& pname, std::uint32_t w, VarDecl::Type t) {
                        const std::string pkey = to_lower_str(pname);
                        if (!mod.vars.contains(pkey)) {
                            VarDecl vd{};
                            vd.name = pname;
                            vd.type = t;
                            vd.width = w;
                            mod.var_order.push_back(pkey);
                            mod.vars[pkey] = std::move(vd);
                        }
                    };
                    if (eat("(")) {
                        std::uint32_t cur_w = 32u;
                        VarDecl::Type cur_t = VarDecl::Type::Reg;
                        while (!at_eof() && cur().text != ")") {
                            if (eat_kw("input") || eat_kw("output") || eat_kw("inout")) {
                                cur_t = VarDecl::Type::Reg;
                                cur_w = 1u;
                                continue;
                            }
                            if (eat_kw("reg")) { cur_t = VarDecl::Type::Reg; cur_w = 1u; continue; }
                            if (eat_kw("integer")) { cur_t = VarDecl::Type::Integer; cur_w = 32u; continue; }
                            if (eat_kw("real")) { cur_t = VarDecl::Type::Real; cur_w = 64u; continue; }
                            if (cur().text == "[") {
                                int msb = 0, lsb = 0;
                                if (!parse_range(msb, lsb)) {
                                    return Diagnostic::error(StatusCode::InvalidArgument, "invalid task arg range");
                                }
                                cur_w = static_cast<std::uint32_t>(std::abs(msb - lsb) + 1);
                                continue;
                            }
                            if (cur().kind == TokKind::Ident) {
                                const std::string pn = advance().text;
                                td.param_names.push_back(pn);
                                ensure_task_var(pn, cur_w, cur_t);
                            }
                            if (!eat(",")) break;
                        }
                        if (auto d = expect(")"); !d.ok()) return d;
                    }
                    if (auto d = expect(";"); !d.ok()) return d;
                    while (!at_eof() && cur().kind == TokKind::Ident) {
                        const std::string pkw = to_lower_str(cur().text);
                        if (pkw != "input" && pkw != "output" && pkw != "inout" &&
                            pkw != "reg" && pkw != "integer" && pkw != "real") break;
                        advance();
                        VarDecl::Type vt = (pkw == "real") ? VarDecl::Type::Real
                                         : (pkw == "integer") ? VarDecl::Type::Integer
                                         : VarDecl::Type::Reg;
                        std::uint32_t vw = (vt == VarDecl::Type::Real) ? 64u : (vt == VarDecl::Type::Integer ? 32u : 1u);
                        if (pkw == "input" || pkw == "output" || pkw == "inout") {
                            if (eat_kw("reg")) vt = VarDecl::Type::Reg;
                            else if (eat_kw("integer")) { vt = VarDecl::Type::Integer; vw = 32u; }
                            else if (eat_kw("real")) { vt = VarDecl::Type::Real; vw = 64u; }
                        }
                        if (cur().text == "[") {
                            int msb = 0, lsb = 0;
                            if (!parse_range(msb, lsb)) {
                                return Diagnostic::error(StatusCode::InvalidArgument, "invalid task local range");
                            }
                            vw = static_cast<std::uint32_t>(std::abs(msb - lsb) + 1);
                        }
                        while (!at_eof() && cur().text != ";") {
                            if (cur().kind == TokKind::Ident) {
                                const std::string vn = advance().text;
                                if (pkw == "input" || pkw == "output" || pkw == "inout") {
                                    td.param_names.push_back(vn);
                                }
                                ensure_task_var(vn, vw, vt);
                            }
                            if (!eat(",")) break;
                        }
                        if (auto d = expect(";"); !d.ok()) return d;
                    }
                    auto blk = std::make_unique<Stmt>();
                    blk->kind = Stmt::Kind::Block;
                    while (!at_eof() && !(cur().kind == TokKind::Ident && to_lower_str(cur().text) == "endtask")) {
                        std::unique_ptr<Stmt> tst;
                        if (auto d = parse_stmt(mod, tst, false); !d.ok()) return d;
                        blk->body.push_back(std::move(tst));
                    }
                    if (auto d = expect("endtask"); !d.ok()) return d;
                    td.body = std::move(blk);
                    mod.tasks[to_lower_str(td.name)] = std::move(td);
                    continue;
                }
                if (peek().kind == TokKind::Ident || peek().text == "#") {
                    /* Hierarchical module instantiation stub (e.g. `ldo xldo(vin, vout, ...);`). */
                    advance();
                    if (eat("#")) {
                        if (eat("(")) {
                            int depth = 1;
                            while (!at_eof() && depth > 0) {
                                const std::string t = advance().text;
                                if (t == "(") ++depth;
                                else if (t == ")") --depth;
                            }
                        }
                    }
                    if (cur().kind == TokKind::Ident) advance();
                    if (eat("(")) {
                        int depth = 1;
                        while (!at_eof() && depth > 0) {
                            const std::string t = advance().text;
                            if (t == "(") ++depth;
                            else if (t == ")") --depth;
                        }
                    }
                    if (auto d = expect(";"); !d.ok()) return d;
                    continue;
                }
            }
            return Diagnostic::error(StatusCode::InvalidArgument,
                                     "unsupported VAMS module item starting at '" + cur().text + "'");
        }
        if (auto d = expect("endmodule"); !d.ok()) return d;

        /* Build flattened MSB-to-LSB pin list. */
        for (const auto& pd : mod.ports) {
            if (pd.is_vector) {
                const int step = (pd.msb >= pd.lsb) ? -1 : 1;
                for (int b = pd.msb; ; b += step) {
                    FlatPortBit fb{};
                    fb.base_name = pd.name;
                    fb.bit_index = b;
                    fb.flat_idx = mod.flat_ports.size();
                    fb.is_output = pd.is_output;
                    fb.is_electrical = pd.is_electrical;
                    fb.is_wreal = pd.is_wreal;
                    mod.flat_ports.push_back(std::move(fb));
                    if (b == pd.lsb) break;
                }
            } else {
                FlatPortBit fb{};
                fb.base_name = pd.name;
                fb.bit_index = -1;
                fb.flat_idx = mod.flat_ports.size();
                fb.is_output = pd.is_output;
                fb.is_electrical = pd.is_electrical;
                fb.is_wreal = pd.is_wreal;
                mod.flat_ports.push_back(std::move(fb));
            }
        }

        /* Allocate branch definitions for digital/wreal outputs first, then electrical V(...) contributions. */
        for (const auto& fb : mod.flat_ports) {
            if (fb.is_output && (!fb.is_electrical || fb.is_wreal)) {
                const std::string key = "dout:" + std::to_string(fb.flat_idx);
                mod.branch_by_key[key] = mod.branches.size();
                mod.branches.push_back(VamsModuleDef::BranchDef{fb.flat_idx, std::nullopt, true, key});
            }
        }
        for (const auto& st : mod.analogs) {
            collect_analog_branches(mod, *st);
        }
        return Diagnostic::success();
    }

    std::optional<std::size_t> find_scalar_port(const VamsModuleDef& mod, const std::string& name) const {
        const std::string low = to_lower_str(name);
        for (const auto& fb : mod.flat_ports) {
            if (to_lower_str(fb.base_name) == low && fb.bit_index == -1) return fb.flat_idx;
        }
        return std::nullopt;
    }

    void collect_analog_branches(VamsModuleDef& mod, const Stmt& st) {
        if (st.kind == Stmt::Kind::ContribV) {
            const auto p = find_scalar_port(mod, st.lhs);
            const std::optional<std::size_t> n = st.lhs2.empty() ? std::nullopt : find_scalar_port(mod, st.lhs2);
            if (p.has_value()) {
                const std::string key = "v:" + to_lower_str(st.lhs) + ":" + to_lower_str(st.lhs2);
                if (!mod.branch_by_key.contains(key)) {
                    mod.branch_by_key[key] = mod.branches.size();
                    mod.branches.push_back(VamsModuleDef::BranchDef{*p, n, false, key});
                }
            }
        }
        for (const auto& b : st.body) {
            if (b) collect_analog_branches(mod, *b);
        }
        for (const auto& b : st.else_body) {
            if (b) collect_analog_branches(mod, *b);
        }
        for (const auto& ci : st.case_items) {
            if (ci.second) collect_analog_branches(mod, *ci.second);
        }
        if (st.default_stmt) collect_analog_branches(mod, *st.default_stmt);
    }

    Diagnostic parse_assign_rhs_tail(std::unique_ptr<Stmt>& st, bool need_semi) {
        if (eat("=")) {
            st->kind = Stmt::Kind::AssignBlocking;
        } else if (eat("<=")) {
            st->kind = Stmt::Kind::AssignNba;
            if (eat("#")) {
                st->has_delay = true;
                if (auto d = parse_primary(st->delay_expr); !d.ok()) return d;
                st->delay_val = st->delay_expr->rval;
            } else if (eat("@")) {
                if (auto d = expect("("); !d.ok()) return d;
                const std::string ek = to_lower_str(cur().text);
                if (ek == "posedge" || ek == "negedge") {
                    advance();
                    st->nba_posedge = (ek == "posedge");
                    st->nba_negedge = (ek == "negedge");
                }
                if (cur().kind != TokKind::Ident) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "expected signal in NBA event control");
                }
                st->nba_event_sig = advance().text;
                st->has_event_nba = true;
                if (auto d = expect(")"); !d.ok()) return d;
            }
        } else {
            return Diagnostic::error(StatusCode::InvalidArgument,
                                     "expected '=' or '<=' after '" + st->lhs + "', got '" + cur().text + "'");
        }
        if (auto d = parse_expr(st->expr); !d.ok()) return d;
        if (need_semi) {
            if (auto d = expect(";"); !d.ok()) return d;
        }
        return Diagnostic::success();
    }

    Diagnostic parse_stmt(VamsModuleDef& mod, std::unique_ptr<Stmt>& out_st, bool in_analog) {
        if (eat(";")) {
            out_st = std::make_unique<Stmt>();
            out_st->kind = Stmt::Kind::Block;
            return Diagnostic::success();
        }
        if (eat_kw("begin")) {
            auto blk = std::make_unique<Stmt>();
            blk->kind = Stmt::Kind::Block;
            while (!at_eof() && !(cur().kind == TokKind::Ident && to_lower_str(cur().text) == "end")) {
                std::unique_ptr<Stmt> child;
                if (auto d = parse_stmt(mod, child, in_analog); !d.ok()) return d;
                blk->body.push_back(std::move(child));
            }
            if (auto d = expect("end"); !d.ok()) return d;
            out_st = std::move(blk);
            return Diagnostic::success();
        }
        if (eat_kw("for")) {
            auto st = std::make_unique<Stmt>();
            st->kind = Stmt::Kind::For;
            if (auto d = expect("("); !d.ok()) return d;
            if (cur().text != ";") {
                auto init_st = std::make_unique<Stmt>();
                init_st->lhs = advance().text;
                if (auto d = parse_assign_rhs_tail(init_st, false); !d.ok()) return d;
                st->for_init = std::move(init_st);
            }
            if (auto d = expect(";"); !d.ok()) return d;
            if (cur().text != ";") {
                if (auto d = parse_expr(st->expr); !d.ok()) return d;
            }
            if (auto d = expect(";"); !d.ok()) return d;
            if (cur().text != ")") {
                auto step_st = std::make_unique<Stmt>();
                step_st->lhs = advance().text;
                if (auto d = parse_assign_rhs_tail(step_st, false); !d.ok()) return d;
                st->for_step = std::move(step_st);
            }
            if (auto d = expect(")"); !d.ok()) return d;
            std::unique_ptr<Stmt> body_st;
            if (auto d = parse_stmt(mod, body_st, in_analog); !d.ok()) return d;
            st->body.push_back(std::move(body_st));
            out_st = std::move(st);
            return Diagnostic::success();
        }
        if (eat_kw("while")) {
            auto st = std::make_unique<Stmt>();
            st->kind = Stmt::Kind::While;
            if (auto d = expect("("); !d.ok()) return d;
            if (auto d = parse_expr(st->expr); !d.ok()) return d;
            if (auto d = expect(")"); !d.ok()) return d;
            std::unique_ptr<Stmt> body_st;
            if (auto d = parse_stmt(mod, body_st, in_analog); !d.ok()) return d;
            st->body.push_back(std::move(body_st));
            out_st = std::move(st);
            return Diagnostic::success();
        }
        if (eat_kw("forever")) {
            mod.has_periodic_always = true;
            auto st = std::make_unique<Stmt>();
            st->kind = Stmt::Kind::Forever;
            std::unique_ptr<Stmt> body_st;
            if (auto d = parse_stmt(mod, body_st, in_analog); !d.ok()) return d;
            st->body.push_back(std::move(body_st));
            out_st = std::move(st);
            return Diagnostic::success();
        }
        if (eat("#")) {
            std::unique_ptr<Expr> dexpr;
            if (auto d = parse_primary(dexpr); !d.ok()) return d;
            auto dst = std::make_unique<Stmt>();
            dst->kind = Stmt::Kind::Delay;
            dst->delay_val = dexpr->rval;
            dst->delay_expr = std::move(dexpr);
            if (eat(";")) {
                out_st = std::move(dst);
                return Diagnostic::success();
            }
            std::unique_ptr<Stmt> sub;
            if (auto d = parse_stmt(mod, sub, in_analog); !d.ok()) return d;
            auto blk = std::make_unique<Stmt>();
            blk->kind = Stmt::Kind::Block;
            blk->body.push_back(std::move(dst));
            blk->body.push_back(std::move(sub));
            out_st = std::move(blk);
            return Diagnostic::success();
        }
        if (eat("@")) {
            auto st = std::make_unique<Stmt>();
            st->kind = Stmt::Kind::EventCtrl;
            if (eat("*")) {
                st->is_wildcard_event = true;
            } else {
                if (auto d = expect("("); !d.ok()) return d;
                if (eat("*")) {
                    st->is_wildcard_event = true;
                } else {
                    while (!at_eof() && cur().text != ")") {
                        EventAtom ev{};
                        const std::string ename = to_lower_str(cur().text);
                        if (ename == "initial_step") {
                            advance();
                            ev.kind = EventAtom::Kind::InitialStep;
                        } else if (ename == "timer") {
                            advance();
                            if (auto d = expect("("); !d.ok()) return d;
                            ev.kind = EventAtom::Kind::Timer;
                            if (auto d = parse_expr(ev.arg0); !d.ok()) return d;
                            if (eat(",")) {
                                if (auto d = parse_expr(ev.arg1); !d.ok()) return d;
                                if (eat(",")) {
                                    if (auto d = parse_expr(ev.arg2); !d.ok()) return d;
                                }
                            }
                            if (auto d = expect(")"); !d.ok()) return d;
                            if (in_analog) {
                                TimerSiteDef td{};
                                td.start_s = ev.arg0 ? ev.arg0->rval : 0.0;
                                td.period_s = ev.arg1 ? ev.arg1->rval : 0.0;
                                td.tol_s = ev.arg2 ? ev.arg2->rval : 0.0;
                                ev.cross_site_id = static_cast<int>(mod.timer_sites.size());
                                mod.timer_sites.push_back(std::move(td));
                            }
                        } else if (ename == "cross") {
                            advance();
                            if (auto d = expect("("); !d.ok()) return d;
                            ev.kind = EventAtom::Kind::Cross;
                            if (auto d = parse_expr(ev.arg0); !d.ok()) return d;
                            if (eat(",")) {
                                if (auto d = parse_expr(ev.arg1); !d.ok()) return d;
                                if (eat(",")) {
                                    std::unique_ptr<Expr> ttol_e;
                                    if (auto d = parse_expr(ttol_e); !d.ok()) return d;
                                    if (eat(",")) {
                                        std::unique_ptr<Expr> vtol_e;
                                        if (auto d = parse_expr(vtol_e); !d.ok()) return d;
                                    }
                                }
                            }
                            if (auto d = expect(")"); !d.ok()) return d;
                            if (in_analog) {
                                const int dir = ev.arg1 ? static_cast<int>(std::llround(ev.arg1->rval)) : 0;
                                std::unique_ptr<Expr> cloned = clone_expr(ev.arg0.get());
                                ev.cross_site_id = static_cast<int>(mod.cross_sites.size());
                                mod.cross_sites.push_back(CrossSiteDef{std::move(cloned), dir});
                            }
                        } else if (ename == "absdelta") {
                            advance();
                            if (auto d = expect("("); !d.ok()) return d;
                            ev.kind = EventAtom::Kind::AbsDelta;
                            if (auto d = parse_expr(ev.arg0); !d.ok()) return d;
                            if (auto d = expect(","); !d.ok()) return d;
                            if (auto d = parse_expr(ev.arg1); !d.ok()) return d;
                            if (eat(",")) {
                                std::unique_ptr<Expr> ttol_e;
                                if (auto d = parse_expr(ttol_e); !d.ok()) return d;
                                if (eat(",")) {
                                    std::unique_ptr<Expr> etol_e;
                                    if (auto d = parse_expr(etol_e); !d.ok()) return d;
                                }
                            }
                            if (auto d = expect(")"); !d.ok()) return d;
                            ev.absdelta_site_id = static_cast<int>(mod.absdelta_count++);
                        } else if (ename == "posedge" || ename == "negedge") {
                            advance();
                            ev.kind = EventAtom::Kind::SignalEdge;
                            ev.posedge = (ename == "posedge");
                            ev.negedge = (ename == "negedge");
                            if (cur().kind != TokKind::Ident) {
                                return Diagnostic::error(StatusCode::InvalidArgument, "expected signal after posedge/negedge");
                            }
                            ev.name = advance().text;
                        } else if (cur().kind == TokKind::Ident) {
                            ev.kind = EventAtom::Kind::VarChange;
                            ev.name = advance().text;
                        } else {
                            return Diagnostic::error(StatusCode::InvalidArgument, "unsupported event atom '" + cur().text + "'");
                        }
                        st->events.push_back(std::move(ev));
                        if (!eat_kw("or") && !eat(",")) break;
                    }
                }
                if (auto d = expect(")"); !d.ok()) return d;
            }
            std::unique_ptr<Stmt> sub;
            if (auto d = parse_stmt(mod, sub, in_analog); !d.ok()) return d;
            st->body.push_back(std::move(sub));
            out_st = std::move(st);
            return Diagnostic::success();
        }
        if (eat_kw("if")) {
            auto st = std::make_unique<Stmt>();
            st->kind = Stmt::Kind::If;
            if (auto d = expect("("); !d.ok()) return d;
            if (auto d = parse_expr(st->expr); !d.ok()) return d;
            if (auto d = expect(")"); !d.ok()) return d;
            std::unique_ptr<Stmt> then_st;
            if (auto d = parse_stmt(mod, then_st, in_analog); !d.ok()) return d;
            st->body.push_back(std::move(then_st));
            if (eat_kw("else")) {
                std::unique_ptr<Stmt> el_st;
                if (auto d = parse_stmt(mod, el_st, in_analog); !d.ok()) return d;
                st->else_body.push_back(std::move(el_st));
            }
            out_st = std::move(st);
            return Diagnostic::success();
        }
        if (eat_kw("case")) {
            auto st = std::make_unique<Stmt>();
            st->kind = Stmt::Kind::Case;
            if (auto d = expect("("); !d.ok()) return d;
            if (auto d = parse_expr(st->expr); !d.ok()) return d;
            if (auto d = expect(")"); !d.ok()) return d;
            while (!at_eof() && !(cur().kind == TokKind::Ident && to_lower_str(cur().text) == "endcase")) {
                if (eat_kw("default")) {
                    eat(":");
                    if (auto d = parse_stmt(mod, st->default_stmt, in_analog); !d.ok()) return d;
                } else {
                    std::vector<std::unique_ptr<Expr>> labels;
                    while (!at_eof() && cur().text != ":") {
                        std::unique_ptr<Expr> le;
                        if (auto d = parse_expr(le); !d.ok()) return d;
                        labels.push_back(std::move(le));
                        if (!eat(",")) break;
                    }
                    if (auto d = expect(":"); !d.ok()) return d;
                    std::unique_ptr<Stmt> item_st;
                    if (auto d = parse_stmt(mod, item_st, in_analog); !d.ok()) return d;
                    st->case_items.emplace_back(std::move(labels), std::move(item_st));
                }
            }
            if (auto d = expect("endcase"); !d.ok()) return d;
            out_st = std::move(st);
            return Diagnostic::success();
        }
        if (cur().kind == TokKind::SysIdent) {
            auto st = std::make_unique<Stmt>();
            st->kind = Stmt::Kind::SysTask;
            st->task_name = to_lower_str(advance().text);
            if (eat("(")) {
                while (!at_eof() && cur().text != ")") {
                    std::unique_ptr<Expr> ae;
                    if (auto d = parse_expr(ae); !d.ok()) return d;
                    st->task_args.push_back(std::move(ae));
                    if (!eat(",")) break;
                }
                if (auto d = expect(")"); !d.ok()) return d;
            }
            if (auto d = expect(";"); !d.ok()) return d;
            out_st = std::move(st);
            return Diagnostic::success();
        }
        if (cur().kind == TokKind::Ident &&
            (cur().text == "V" || cur().text == "I") && peek().text == "(") {
            const bool is_v = (advance().text == "V");
            if (auto d = expect("("); !d.ok()) return d;
            if (cur().kind != TokKind::Ident) {
                return Diagnostic::error(StatusCode::InvalidArgument, "expected port name in V()/I() contribution");
            }
            std::string p1 = advance().text;
            std::string p2;
            if (eat(",")) {
                if (cur().kind != TokKind::Ident) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "expected ref port name in V()/I() contribution");
                }
                p2 = advance().text;
            }
            if (auto d = expect(")"); !d.ok()) return d;
            if (auto d = expect("<+"); !d.ok()) return d;
            auto st = std::make_unique<Stmt>();
            st->kind = is_v ? Stmt::Kind::ContribV : Stmt::Kind::ContribI;
            st->lhs = std::move(p1);
            st->lhs2 = std::move(p2);
            if (auto d = parse_expr(st->expr); !d.ok()) return d;
            if (auto d = expect(";"); !d.ok()) return d;
            out_st = std::move(st);
            return Diagnostic::success();
        }
        if (eat("{")) {
            auto st = std::make_unique<Stmt>();
            while (!at_eof() && cur().text != "}") {
                if (cur().kind != TokKind::Ident) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "expected identifier in LHS concatenation");
                }
                st->lhs_concat.push_back(advance().text);
                if (!eat(",")) break;
            }
            if (auto d = expect("}"); !d.ok()) return d;
            if (!st->lhs_concat.empty()) st->lhs = st->lhs_concat.front();
            if (auto d = parse_assign_rhs_tail(st, true); !d.ok()) return d;
            out_st = std::move(st);
            return Diagnostic::success();
        }
        if (cur().kind == TokKind::Ident) {
            auto st = std::make_unique<Stmt>();
            st->lhs = advance().text;
            if (cur().text == ";" || cur().text == "(") {
                st->kind = Stmt::Kind::TaskCall;
                st->task_name = st->lhs;
                if (eat("(")) {
                    while (!at_eof() && cur().text != ")") {
                        std::unique_ptr<Expr> ae;
                        if (auto d = parse_expr(ae); !d.ok()) return d;
                        st->task_args.push_back(std::move(ae));
                        if (!eat(",")) break;
                    }
                    if (auto d = expect(")"); !d.ok()) return d;
                }
                if (auto d = expect(";"); !d.ok()) return d;
                out_st = std::move(st);
                return Diagnostic::success();
            }
            if (eat("[")) {
                if (auto d = parse_expr(st->lhs_bit_expr); !d.ok()) return d;
                if (auto d = expect("]"); !d.ok()) return d;
            }
            if (auto d = parse_assign_rhs_tail(st, true); !d.ok()) return d;
            out_st = std::move(st);
            return Diagnostic::success();
        }
        return Diagnostic::error(StatusCode::InvalidArgument, "unexpected token in VAMS statement: '" + cur().text + "'");
    }

    static std::unique_ptr<Expr> clone_expr(const Expr* e) {
        if (!e) return nullptr;
        auto c = std::make_unique<Expr>();
        c->kind = e->kind;
        c->text = e->text;
        c->text2 = e->text2;
        c->rval = e->rval;
        c->uval = e->uval;
        c->width = e->width;
        c->is_real = e->is_real;
        c->is_highz = e->is_highz;
        c->dir = e->dir;
        c->call_site_id = e->call_site_id;
        c->args.reserve(e->args.size());
        for (const auto& a : e->args) c->args.push_back(clone_expr(a.get()));
        return c;
    }

    /* Precedence-climbing expression parser */
    Diagnostic parse_expr(std::unique_ptr<Expr>& out) {
        if (auto d = parse_binop(out, 1); !d.ok()) return d;
        if (eat("?")) {
            auto t = std::make_unique<Expr>();
            t->kind = Expr::Kind::Ternary;
            t->args.push_back(std::move(out));
            std::unique_ptr<Expr> a, b;
            if (auto d = parse_expr(a); !d.ok()) return d;
            if (auto d = expect(":"); !d.ok()) return d;
            if (auto d = parse_expr(b); !d.ok()) return d;
            t->args.push_back(std::move(a));
            t->args.push_back(std::move(b));
            out = std::move(t);
        }
        return Diagnostic::success();
    }

    static int binop_prec(std::string_view op) noexcept {
        if (op == "||") return 1;
        if (op == "&&") return 2;
        if (op == "|") return 3;
        if (op == "^") return 4;
        if (op == "&") return 5;
        if (op == "==" || op == "!=") return 6;
        if (op == "<" || op == "<=" || op == ">" || op == ">=") return 7;
        if (op == "<<" || op == ">>") return 8;
        if (op == "+" || op == "-") return 9;
        if (op == "*" || op == "/" || op == "%") return 10;
        return 0;
    }

    Diagnostic parse_binop(std::unique_ptr<Expr>& out, int min_prec) {
        if (auto d = parse_unary(out); !d.ok()) return d;
        while (cur().kind == TokKind::Op) {
            const int prec = binop_prec(cur().text);
            if (prec < min_prec) break;
            const std::string op = advance().text;
            std::unique_ptr<Expr> rhs;
            if (auto d = parse_binop(rhs, prec + 1); !d.ok()) return d;
            auto b = std::make_unique<Expr>();
            b->kind = Expr::Kind::Binary;
            b->text = op;
            b->args.push_back(std::move(out));
            b->args.push_back(std::move(rhs));
            out = std::move(b);
        }
        return Diagnostic::success();
    }

    Diagnostic parse_unary(std::unique_ptr<Expr>& out) {
        if (cur().kind == TokKind::Op &&
            (cur().text == "+" || cur().text == "-" || cur().text == "!" || cur().text == "~")) {
            const std::string op = advance().text;
            std::unique_ptr<Expr> sub;
            if (auto d = parse_unary(sub); !d.ok()) return d;
            auto u = std::make_unique<Expr>();
            u->kind = Expr::Kind::Unary;
            u->text = op;
            if (op == "-" && sub->kind == Expr::Kind::Num) {
                u->kind = Expr::Kind::Num;
                u->rval = -sub->rval;
                u->is_real = true;
                u->width = 32u;
                out = std::move(u);
                return Diagnostic::success();
            }
            u->args.push_back(std::move(sub));
            out = std::move(u);
            return Diagnostic::success();
        }
        return parse_primary(out);
    }

    Diagnostic parse_primary(std::unique_ptr<Expr>& out) {
        if (eat("(")) {
            if (auto d = parse_expr(out); !d.ok()) return d;
            return expect(")");
        }
        if (eat("'{")) {
            auto arr = std::make_unique<Expr>();
            arr->kind = Expr::Kind::ArrayLit;
            while (!at_eof() && cur().text != "}") {
                std::unique_ptr<Expr> item;
                if (auto d = parse_expr(item); !d.ok()) return d;
                arr->args.push_back(std::move(item));
                if (!eat(",")) break;
            }
            if (auto d = expect("}"); !d.ok()) return d;
            out = std::move(arr);
            return Diagnostic::success();
        }
        if (eat("{")) {
            auto cat = std::make_unique<Expr>();
            cat->kind = Expr::Kind::Concat;
            while (!at_eof() && cur().text != "}") {
                std::unique_ptr<Expr> part;
                if (auto d = parse_expr(part); !d.ok()) return d;
                cat->args.push_back(std::move(part));
                if (!eat(",")) break;
            }
            if (auto d = expect("}"); !d.ok()) return d;
            out = std::move(cat);
            return Diagnostic::success();
        }
        if (cur().kind == TokKind::Number) {
            const Token tk = advance();
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Num;
            e->rval = tk.real_val;
            e->uval = tk.int_val;
            e->width = 32u;
            e->is_real = tk.is_real;
            out = std::move(e);
            return Diagnostic::success();
        }
        if (cur().kind == TokKind::SizedLit) {
            const Token tk = advance();
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Sized;
            e->uval = tk.int_val;
            e->rval = static_cast<double>(tk.int_val);
            e->width = tk.width;
            e->is_real = false;
            e->is_highz = tk.is_highz;
            out = std::move(e);
            return Diagnostic::success();
        }
        if (cur().kind == TokKind::String) {
            const Token tk = advance();
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Str;
            e->text = tk.text;
            out = std::move(e);
            return Diagnostic::success();
        }
        if (cur().kind == TokKind::SysIdent) {
            const std::string name = to_lower_str(advance().text);
            auto e = std::make_unique<Expr>();
            if (name == "$abstime") {
                e->kind = Expr::Kind::AbsTime;
                e->is_real = true;
                out = std::move(e);
                return Diagnostic::success();
            }
            e->kind = Expr::Kind::Call;
            e->text = name;
            if (eat("(")) {
                while (!at_eof() && cur().text != ")") {
                    std::unique_ptr<Expr> a;
                    if (auto d = parse_expr(a); !d.ok()) return d;
                    e->args.push_back(std::move(a));
                    if (!eat(",")) break;
                }
                if (auto d = expect(")"); !d.ok()) return d;
            }
            out = std::move(e);
            return Diagnostic::success();
        }
        if (cur().kind == TokKind::Ident) {
            const std::string id = advance().text;
            if (id == "V" && eat("(")) {
                auto e = std::make_unique<Expr>();
                e->kind = Expr::Kind::Voltage;
                e->is_real = true;
                if (cur().kind != TokKind::Ident) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "expected port name in V()");
                }
                e->text = advance().text;
                if (eat(",")) {
                    if (cur().kind != TokKind::Ident) {
                        return Diagnostic::error(StatusCode::InvalidArgument, "expected ref port name in V()");
                    }
                    e->text2 = advance().text;
                }
                if (auto d = expect(")"); !d.ok()) return d;
                out = std::move(e);
                return Diagnostic::success();
            }
            if (to_lower_str(id) == "last_crossing" && eat("(")) {
                auto e = std::make_unique<Expr>();
                e->kind = Expr::Kind::LastCrossing;
                e->is_real = true;
                std::unique_ptr<Expr> sig_e;
                if (auto d = parse_expr(sig_e); !d.ok()) return d;
                e->args.push_back(std::move(sig_e));
                if (eat(",")) {
                    std::unique_ptr<Expr> dir_e;
                    if (auto d = parse_expr(dir_e); !d.ok()) return d;
                    e->dir = static_cast<int>(std::llround(dir_e->rval));
                }
                if (auto d = expect(")"); !d.ok()) return d;
                out = std::move(e);
                return Diagnostic::success();
            }
            if (eat("(")) {
                auto e = std::make_unique<Expr>();
                e->kind = Expr::Kind::Call;
                e->text = to_lower_str(id);
                e->is_real = true;
                if (cur_mod_ != nullptr &&
                    (e->text == "transition" || e->text == "slew" || e->text == "ddt" ||
                     e->text == "idt" || e->text == "idtmod" || e->text == "laplace_nd")) {
                    e->call_site_id = static_cast<int>(cur_mod_->analog_op_count++);
                }
                while (!at_eof() && cur().text != ")") {
                    std::unique_ptr<Expr> a;
                    if (auto d = parse_expr(a); !d.ok()) return d;
                    e->args.push_back(std::move(a));
                    if (!eat(",")) break;
                }
                if (auto d = expect(")"); !d.ok()) return d;
                out = std::move(e);
                return Diagnostic::success();
            }
            if (eat("[")) {
                std::unique_ptr<Expr> idx1;
                if (auto d = parse_expr(idx1); !d.ok()) return d;
                if (eat(":")) {
                    std::unique_ptr<Expr> idx2;
                    if (auto d = parse_expr(idx2); !d.ok()) return d;
                    if (auto d = expect("]"); !d.ok()) return d;
                    auto e = std::make_unique<Expr>();
                    e->kind = Expr::Kind::PartSelect;
                    e->text = id;
                    e->args.push_back(std::move(idx1));
                    e->args.push_back(std::move(idx2));
                    out = std::move(e);
                    return Diagnostic::success();
                }
                if (auto d = expect("]"); !d.ok()) return d;
                auto e = std::make_unique<Expr>();
                e->kind = Expr::Kind::BitSelect;
                e->text = id;
                e->args.push_back(std::move(idx1));
                out = std::move(e);
                return Diagnostic::success();
            }
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Ident;
            e->text = id;
            out = std::move(e);
            return Diagnostic::success();
        }
        return Diagnostic::error(StatusCode::InvalidArgument,
                                 "unexpected token in VAMS expression: '" + cur().text + "'");
    }

    const std::vector<Token>& toks_;
    std::size_t pos_{0u};
    VamsModuleDef* cur_mod_{nullptr};
};

/* ==================== Value & IEEE 1364 Sizing ==================== */

struct Val {
    std::uint64_t uval{0u};
    std::uint32_t width{32u};
    bool is_real{false};
    double rval{0.0};
    bool is_str{false};
    std::string sval;

    double as_double() const noexcept { return is_real ? rval : static_cast<double>(uval); }
    bool as_bool() const noexcept { return is_real ? (rval != 0.0) : (uval != 0u); }
};

std::uint64_t mask_width(std::uint64_t v, std::uint32_t w) noexcept {
    if (w == 0u) return 0u;
    if (w >= 64u) return v;
    return v & ((std::uint64_t{1} << w) - 1u);
}

/* ==================== Module Cache ==================== */

std::mutex& cache_mutex() {
    static std::mutex m;
    return m;
}

std::unordered_map<std::string, std::shared_ptr<const VamsModuleDef>>& module_cache() {
    static std::unordered_map<std::string, std::shared_ptr<const VamsModuleDef>> c;
    return c;
}

Diagnostic load_vams_module(
    const std::string& file_path,
    const std::string& module_name,
    std::shared_ptr<const VamsModuleDef>& out_mod) {
    std::error_code ec;
    const auto fsize = std::filesystem::file_size(file_path, ec);
    const auto ftime = std::filesystem::last_write_time(file_path, ec);
    const std::string key = file_path + "|" + to_lower_str(module_name) + "|" +
                            std::to_string(fsize) + "|" + std::to_string(ftime.time_since_epoch().count());
    {
        std::lock_guard<std::mutex> lock(cache_mutex());
        if (auto it = module_cache().find(key); it != module_cache().end()) {
            out_mod = it->second;
            return Diagnostic::success();
        }
    }
    std::string text;
    double time_unit_s = 1.0;
    if (auto d = preprocess_vams_file(file_path, text, time_unit_s); !d.ok()) return d;
    std::vector<Token> toks;
    if (auto d = tokenize_vams(text, toks); !d.ok()) return d;
    VamsParser parser(toks);
    auto mod = std::make_shared<VamsModuleDef>();
    if (auto d = parser.parse_module(module_name, *mod); !d.ok()) return d;
    mod->file_path = file_path;
    mod->time_unit_s = time_unit_s;
    {
        std::lock_guard<std::mutex> lock(cache_mutex());
        module_cache()[key] = mod;
    }
    out_mod = std::move(mod);
    return Diagnostic::success();
}

/* ==================== Runtime Helpers ==================== */

struct AnalogOpState {
    bool initialized{false};
    double prev_x{0.0};
    double prev_y{0.0};
    double prev_t{0.0};
    double target{0.0};
    double start_val{0.0};
    double start_t{0.0};
    double x1{0.0};
    double x2{0.0};
    double y1{0.0};
    double y2{0.0};
};

struct CrossState {
    bool initialized{false};
    bool has_nonzero{false};
    double last_nz_val{0.0};
    bool touched_zero{false};
    double touch_time{0.0};
    double prev_val{0.0};
    double prev_time{0.0};
    double last_cross_time{-1.0};
};

struct DigitalSnapshot {
    double time_s{0.0};
    std::unordered_map<std::string, Val> vars;
};

struct EvalEnv {
    const VamsModuleDef* mod{nullptr};
    std::unordered_map<std::string, Val> vars;
    std::unordered_map<std::string, std::string> str_params;
    std::span<const double> port_v;
    double vdd_volts{1.0};
    double abstime{0.0};
    double prev_time_s{0.0};
    bool is_tran{false};
    std::vector<CrossState>* cross_states{nullptr};
    std::vector<double>* internal_elec_v{nullptr};
    std::vector<AnalogOpState>* op_states{nullptr};

    std::uint32_t port_width(const std::string& name) const noexcept {
        const std::string low = to_lower_str(name);
        for (const auto& pd : mod->ports) {
            if (to_lower_str(pd.name) == low) {
                return pd.is_vector ? static_cast<std::uint32_t>(std::abs(pd.msb - pd.lsb) + 1) : 1u;
            }
        }
        return 32u;
    }

    std::uint64_t read_port_bits(const std::string& name) const noexcept {
        const std::string low = to_lower_str(name);
        std::uint64_t val = 0u;
        const double thresh = 0.5 * vdd_volts;
        for (const auto& fb : mod->flat_ports) {
            if (to_lower_str(fb.base_name) == low) {
                const bool high = (fb.flat_idx < port_v.size()) && (port_v[fb.flat_idx] >= thresh);
                val = (val << 1u) | (high ? std::uint64_t{1} : std::uint64_t{0});
            }
        }
        return val;
    }

    std::uint32_t self_width(const Expr* e) const noexcept {
        if (!e) return 32u;
        switch (e->kind) {
            case Expr::Kind::Num: return 32u;
            case Expr::Kind::Sized: return e->width;
            case Expr::Kind::Str: return 0u;
            case Expr::Kind::Ident: {
                const std::string low = to_lower_str(e->text);
                if (auto it = vars.find(low); it != vars.end()) return it->second.width;
                return port_width(e->text);
            }
            case Expr::Kind::BitSelect: return 1u;
            case Expr::Kind::PartSelect: {
                if (e->args.size() >= 2u) {
                    const int a = static_cast<int>(std::llround(e->args[0]->rval));
                    const int b = static_cast<int>(std::llround(e->args[1]->rval));
                    return static_cast<std::uint32_t>(std::abs(a - b) + 1);
                }
                return 1u;
            }
            case Expr::Kind::Concat: {
                std::uint32_t w = 0u;
                for (const auto& a : e->args) w += self_width(a.get());
                return w;
            }
            case Expr::Kind::Unary:
                return (e->text == "!") ? 1u : (e->args.empty() ? 32u : self_width(e->args[0].get()));
            case Expr::Kind::Binary: {
                const auto& op = e->text;
                if (op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=" ||
                    op == "&&" || op == "||") {
                    return 1u;
                }
                const std::uint32_t lw = e->args.size() >= 1u ? self_width(e->args[0].get()) : 32u;
                const std::uint32_t rw = e->args.size() >= 2u ? self_width(e->args[1].get()) : 32u;
                if (op == "<<" || op == ">>") return lw;
                return std::max(lw, rw);
            }
            case Expr::Kind::Ternary:
                return (e->args.size() >= 3u)
                           ? std::max(self_width(e->args[1].get()), self_width(e->args[2].get()))
                           : 32u;
            case Expr::Kind::Voltage:
            case Expr::Kind::AbsTime:
            case Expr::Kind::LastCrossing:
                return 64u;
            case Expr::Kind::Call:
            case Expr::Kind::ArrayLit:
                return 64u;
        }
        return 32u;
    }

    Val eval(const Expr* e, std::uint32_t ctx_w = 0u) const {
        Val out{};
        if (!e) return out;
        switch (e->kind) {
            case Expr::Kind::Num:
                out.is_real = e->is_real;
                out.rval = e->rval;
                out.width = (ctx_w > 0u) ? ctx_w : 32u;
                out.uval = e->is_real ? static_cast<std::uint64_t>(std::max(0.0, e->rval))
                                      : mask_width(e->uval, out.width);
                return out;
            case Expr::Kind::Sized:
                out.is_real = false;
                out.width = (ctx_w > 0u) ? std::max(ctx_w, e->width) : e->width;
                out.uval = mask_width(e->uval, out.width);
                out.rval = static_cast<double>(out.uval);
                return out;
            case Expr::Kind::Str:
                out.is_str = true;
                out.sval = e->text;
                return out;
            case Expr::Kind::Ident: {
                const std::string low = to_lower_str(e->text);
                if (auto sit = str_params.find(low); sit != str_params.end()) {
                    out.is_str = true;
                    out.sval = sit->second;
                    return out;
                }
                if (auto it = vars.find(low); it != vars.end()) {
                    out = it->second;
                    if (!out.is_real && ctx_w > 0u) {
                        out.width = std::max(out.width, ctx_w);
                        out.uval = mask_width(out.uval, out.width);
                        out.rval = static_cast<double>(out.uval);
                    }
                    return out;
                }
                const std::uint32_t pw = port_width(e->text);
                out.width = (ctx_w > 0u) ? std::max(ctx_w, pw) : pw;
                out.uval = mask_width(read_port_bits(e->text), out.width);
                out.rval = static_cast<double>(out.uval);
                return out;
            }
            case Expr::Kind::BitSelect: {
                const int b = e->args.empty() ? 0 : static_cast<int>(std::llround(eval(e->args[0].get()).as_double()));
                const std::string low = to_lower_str(e->text);
                if (mod != nullptr) {
                    if (auto vit = mod->vars.find(low); vit != mod->vars.end() && vit->second.is_array) {
                        const std::string ekey = low + "[" + std::to_string(b) + "]";
                        if (auto eit = vars.find(ekey); eit != vars.end()) {
                            return eit->second;
                        }
                        out.is_real = (vit->second.type == VarDecl::Type::Real || vit->second.type == VarDecl::Type::ParamReal);
                        out.width = out.is_real ? 64u : vit->second.width;
                        return out;
                    }
                }
                const std::uint64_t base = read_var_or_port(e->text);
                out.width = 1u;
                out.uval = (b >= 0 && b < 64) ? ((base >> static_cast<unsigned>(b)) & std::uint64_t{1}) : 0u;
                out.rval = static_cast<double>(out.uval);
                return out;
            }
            case Expr::Kind::PartSelect: {
                const std::uint64_t base = read_var_or_port(e->text);
                const int hi = e->args.size() >= 1u ? static_cast<int>(std::llround(eval(e->args[0].get()).as_double())) : 0;
                const int lo = e->args.size() >= 2u ? static_cast<int>(std::llround(eval(e->args[1].get()).as_double())) : 0;
                const int a = std::max(hi, lo);
                const int b = std::min(hi, lo);
                const std::uint32_t w = static_cast<std::uint32_t>(std::max(1, a - b + 1));
                out.width = w;
                out.uval = (b >= 0 && b < 64) ? mask_width(base >> static_cast<unsigned>(b), w) : 0u;
                out.rval = static_cast<double>(out.uval);
                return out;
            }
            case Expr::Kind::Concat: {
                std::uint64_t acc = 0u;
                std::uint32_t total_w = 0u;
                for (const auto& a : e->args) {
                    const std::uint32_t aw = self_width(a.get());
                    const Val av = eval(a.get(), aw);
                    if (aw >= 64u) acc = av.uval;
                    else acc = (acc << aw) | mask_width(av.uval, aw);
                    total_w += aw;
                }
                out.width = total_w;
                out.uval = mask_width(acc, total_w);
                out.rval = static_cast<double>(out.uval);
                return out;
            }
            case Expr::Kind::Unary: {
                const Val v = eval(e->args[0].get(), ctx_w);
                if (e->text == "+") return v;
                if (e->text == "-") {
                    if (v.is_real || ctx_w == 0u) { out.is_real = true; out.rval = -v.as_double(); return out; }
                    out.width = std::max(v.width, ctx_w);
                    out.uval = mask_width(static_cast<std::uint64_t>(0) - v.uval, out.width);
                    out.rval = -v.as_double();
                    return out;
                }
                if (e->text == "!") {
                    out.width = 1u;
                    out.uval = v.as_bool() ? 0u : 1u;
                    out.rval = static_cast<double>(out.uval);
                    return out;
                }
                if (e->text == "~") {
                    out.width = std::max(v.width, ctx_w);
                    out.uval = mask_width(~v.uval, out.width);
                    out.rval = static_cast<double>(out.uval);
                    return out;
                }
                return out;
            }
            case Expr::Kind::Binary: {
                const auto& op = e->text;
                if (op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=") {
                    const std::uint32_t cmp_w =
                        std::max(self_width(e->args[0].get()), self_width(e->args[1].get()));
                    const Val a = eval(e->args[0].get(), cmp_w);
                    const Val b = eval(e->args[1].get(), cmp_w);
                    bool res = false;
                    if (a.is_real || b.is_real) {
                        const double da = a.as_double();
                        const double db = b.as_double();
                        if (op == "==") res = (da == db);
                        else if (op == "!=") res = (da != db);
                        else if (op == "<") res = (da < db);
                        else if (op == "<=") res = (da <= db);
                        else if (op == ">") res = (da > db);
                        else if (op == ">=") res = (da >= db);
                    } else {
                        const std::uint64_t ua = mask_width(a.uval, cmp_w);
                        const std::uint64_t ub = mask_width(b.uval, cmp_w);
                        if (op == "==") res = (ua == ub);
                        else if (op == "!=") res = (ua != ub);
                        else if (op == "<") res = (ua < ub);
                        else if (op == "<=") res = (ua <= ub);
                        else if (op == ">") res = (ua > ub);
                        else if (op == ">=") res = (ua >= ub);
                    }
                    out.width = 1u;
                    out.uval = res ? 1u : 0u;
                    out.rval = static_cast<double>(out.uval);
                    return out;
                }
                if (op == "&&" || op == "||") {
                    const bool a = eval(e->args[0].get()).as_bool();
                    const bool b = eval(e->args[1].get()).as_bool();
                    out.width = 1u;
                    out.uval = (op == "&&" ? (a && b) : (a || b)) ? 1u : 0u;
                    out.rval = static_cast<double>(out.uval);
                    return out;
                }
                if (op == "+" || op == "-" || op == "*" || op == "/" || op == "%") {
                    const Val a0 = eval(e->args[0].get(), 0u);
                    const Val b0 = eval(e->args[1].get(), 0u);
                    if (a0.is_real || b0.is_real) {
                        const double da = a0.as_double();
                        const double db = b0.as_double();
                        out.is_real = true;
                        if (op == "+") out.rval = da + db;
                        else if (op == "-") out.rval = da - db;
                        else if (op == "*") out.rval = da * db;
                        else if (op == "/") out.rval = (db != 0.0) ? (da / db) : 0.0;
                        else if (op == "%") out.rval = (db != 0.0) ? std::fmod(da, db) : 0.0;
                        out.uval = static_cast<std::uint64_t>(std::max(0.0, out.rval));
                        return out;
                    }
                }
                const std::uint32_t op_w = std::max({ctx_w, self_width(e->args[0].get()), self_width(e->args[1].get())});
                const Val a = eval(e->args[0].get(), (op == "<<" || op == ">>") ? ctx_w : op_w);
                const Val b = eval(e->args[1].get(), (op == "<<" || op == ">>") ? 0u : op_w);
                if (a.is_real || b.is_real) {
                    const double da = a.as_double();
                    const double db = b.as_double();
                    out.is_real = true;
                    if (op == "+") out.rval = da + db;
                    else if (op == "-") out.rval = da - db;
                    else if (op == "*") out.rval = da * db;
                    else if (op == "/") out.rval = (db != 0.0) ? (da / db) : 0.0;
                    else if (op == "%") out.rval = (db != 0.0) ? std::fmod(da, db) : 0.0;
                    out.uval = static_cast<std::uint64_t>(std::max(0.0, out.rval));
                    return out;
                }
                out.width = (op == "<<" || op == ">>") ? a.width : op_w;
                if (op == "+") out.uval = mask_width(a.uval + b.uval, out.width);
                else if (op == "-") out.uval = mask_width(a.uval - b.uval, out.width);
                else if (op == "*") out.uval = mask_width(a.uval * b.uval, out.width);
                else if (op == "/") out.uval = (b.uval != 0u) ? mask_width(a.uval / b.uval, out.width) : 0u;
                else if (op == "%") out.uval = (b.uval != 0u) ? mask_width(a.uval % b.uval, out.width) : 0u;
                else if (op == "&") out.uval = mask_width(a.uval & b.uval, out.width);
                else if (op == "|") out.uval = mask_width(a.uval | b.uval, out.width);
                else if (op == "^") out.uval = mask_width(a.uval ^ b.uval, out.width);
                else if (op == "<<") out.uval = (b.uval >= 64u) ? 0u : mask_width(a.uval << b.uval, out.width);
                else if (op == ">>") out.uval = (b.uval >= 64u) ? 0u : (a.uval >> b.uval);
                out.rval = static_cast<double>(out.uval);
                return out;
            }
            case Expr::Kind::Ternary: {
                const bool cond = eval(e->args[0].get()).as_bool();
                return eval(cond ? e->args[1].get() : e->args[2].get(), ctx_w);
            }
            case Expr::Kind::Voltage: {
                const double vp = read_port_voltage(e->text);
                const double vn = e->text2.empty() ? 0.0 : read_port_voltage(e->text2);
                out.is_real = true;
                out.rval = vp - vn;
                return out;
            }
            case Expr::Kind::AbsTime:
                out.is_real = true;
                out.rval = abstime;
                return out;
            case Expr::Kind::LastCrossing: {
                out.is_real = true;
                out.rval = -1.0;
                if (cross_states != nullptr && !e->args.empty()) {
                    for (std::size_t i = 0u; i < mod->cross_sites.size() && i < cross_states->size(); ++i) {
                        if (mod->cross_sites[i].dir == e->dir) {
                            out.rval = (*cross_states)[i].last_cross_time;
                            break;
                        }
                    }
                }
                return out;
            }
            case Expr::Kind::ArrayLit:
                out.is_real = true;
                out.rval = e->args.empty() ? 0.0 : eval(e->args[0].get()).as_double();
                return out;
            case Expr::Kind::Call: {
                out.is_real = true;
                const std::string& fn = e->text;
                if (fn == "$temperature") { out.rval = 300.15; return out; }
                if (fn == "$vt") { out.rval = 1.380649e-23 * 300.15 / 1.602176634e-19; return out; }
                if (fn == "white_noise" || fn == "flicker_noise" || fn == "$bound_step") { out.rval = 0.0; return out; }
                auto arg_d = [&](std::size_t idx, double def_v = 0.0) -> double {
                    return (idx < e->args.size()) ? eval(e->args[idx].get()).as_double() : def_v;
                };
                if (fn == "abs") { out.rval = std::abs(arg_d(0)); return out; }
                if (fn == "sqrt") { out.rval = std::sqrt(std::max(0.0, arg_d(0))); return out; }
                if (fn == "exp") { out.rval = std::exp(std::clamp(arg_d(0), -80.0, 80.0)); return out; }
                if (fn == "limexp") { out.rval = std::exp(std::clamp(arg_d(0), -80.0, 80.0)); return out; }
                if (fn == "ln") { out.rval = std::log(std::max(1.0e-300, arg_d(0))); return out; }
                if (fn == "log") { out.rval = std::log10(std::max(1.0e-300, arg_d(0))); return out; }
                if (fn == "sin") { out.rval = std::sin(arg_d(0)); return out; }
                if (fn == "cos") { out.rval = std::cos(arg_d(0)); return out; }
                if (fn == "tan") { out.rval = std::tan(arg_d(0)); return out; }
                if (fn == "asin") { out.rval = std::asin(std::clamp(arg_d(0), -1.0, 1.0)); return out; }
                if (fn == "acos") { out.rval = std::acos(std::clamp(arg_d(0), -1.0, 1.0)); return out; }
                if (fn == "atan") { out.rval = std::atan(arg_d(0)); return out; }
                if (fn == "atan2") { out.rval = std::atan2(arg_d(0), arg_d(1)); return out; }
                if (fn == "sinh") { out.rval = std::sinh(std::clamp(arg_d(0), -80.0, 80.0)); return out; }
                if (fn == "cosh") { out.rval = std::cosh(std::clamp(arg_d(0), -80.0, 80.0)); return out; }
                if (fn == "tanh") { out.rval = std::tanh(arg_d(0)); return out; }
                if (fn == "pow") { out.rval = std::pow(arg_d(0), arg_d(1)); return out; }
                if (fn == "min") { out.rval = std::min(arg_d(0), arg_d(1)); return out; }
                if (fn == "max") { out.rval = std::max(arg_d(0), arg_d(1)); return out; }
                if (fn == "floor") { out.rval = std::floor(arg_d(0)); return out; }
                if (fn == "ceil") { out.rval = std::ceil(arg_d(0)); return out; }
                if (fn == "hypot") { out.rval = std::hypot(arg_d(0), arg_d(1)); return out; }

                /* Stateful Verilog-A analog operators */
                if (op_states != nullptr && e->call_site_id >= 0 &&
                    static_cast<std::size_t>(e->call_site_id) < op_states->size()) {
                    auto& st = (*op_states)[static_cast<std::size_t>(e->call_site_id)];
                    const double dt = is_tran ? std::max(0.0, abstime - prev_time_s) : 0.0;
                    if (fn == "transition") {
                        const double target = arg_d(0);
                        const double tr = std::max(1.0e-15, arg_d(2, 1.0e-12));
                        const double tf = std::max(1.0e-15, (e->args.size() >= 4u) ? arg_d(3, tr) : tr);
                        if (!is_tran || !st.initialized || abstime <= 1.0e-18) {
                            st.initialized = true;
                            st.prev_x = target;
                            st.prev_y = target;
                            st.target = target;
                            st.start_val = target;
                            st.start_t = abstime;
                            out.rval = target;
                            return out;
                        }
                        const double rate = (target >= st.prev_y) ? (std::abs(target - st.start_val) / tr)
                                                                  : (std::abs(target - st.start_val) / tf);
                        if (std::abs(target - st.target) > 1.0e-15) {
                            st.start_val = st.prev_y;
                            st.start_t = prev_time_s;
                            st.target = target;
                        }
                        const double eff_rate = std::max(rate, std::abs(target - st.prev_y) / std::max(dt, tr));
                        double ny = target;
                        if (dt > 0.0 && target > st.prev_y) ny = std::min(target, st.prev_y + eff_rate * dt);
                        else if (dt > 0.0 && target < st.prev_y) ny = std::max(target, st.prev_y - eff_rate * dt);
                        st.prev_y = ny;
                        st.prev_x = target;
                        st.prev_t = abstime;
                        out.rval = ny;
                        return out;
                    }
                    if (fn == "slew") {
                        const double target = arg_d(0);
                        const double pos_rate = std::max(1.0e-15, std::abs(arg_d(1, 1.0e12)));
                        const double neg_rate = -std::max(1.0e-15, std::abs((e->args.size() >= 3u) ? arg_d(2, -pos_rate) : -pos_rate));
                        if (!is_tran || !st.initialized || abstime <= 1.0e-18) {
                            st.initialized = true;
                            st.prev_x = target;
                            st.prev_y = target;
                            st.prev_t = abstime;
                            out.rval = target;
                            return out;
                        }
                        double ny = st.prev_y;
                        if (dt > 0.0) {
                            const double lo = st.prev_y + neg_rate * dt;
                            const double hi = st.prev_y + pos_rate * dt;
                            ny = std::clamp(target, lo, hi);
                        }
                        st.prev_x = target;
                        st.prev_y = ny;
                        st.prev_t = abstime;
                        out.rval = ny;
                        return out;
                    }
                    if (fn == "ddt") {
                        const double x = arg_d(0);
                        if (!is_tran || !st.initialized || dt <= 0.0) {
                            st.initialized = true;
                            st.prev_x = x;
                            st.prev_y = 0.0;
                            st.prev_t = abstime;
                            out.rval = 0.0;
                            return out;
                        }
                        const double dy = (x - st.prev_x) / dt;
                        st.prev_x = x;
                        st.prev_y = dy;
                        st.prev_t = abstime;
                        out.rval = dy;
                        return out;
                    }
                    if (fn == "idt" || fn == "idtmod") {
                        const double x = arg_d(0);
                        const double ic = (e->args.size() >= 2u) ? arg_d(1, 0.0) : 0.0;
                        double y = ic;
                        if (!is_tran || !st.initialized || abstime <= 1.0e-18) {
                            st.initialized = true;
                            st.prev_x = x;
                            st.prev_y = ic;
                            st.prev_t = abstime;
                            y = ic;
                        } else {
                            y = st.prev_y + 0.5 * (x + st.prev_x) * dt;
                            st.prev_x = x;
                            st.prev_y = y;
                            st.prev_t = abstime;
                        }
                        if (fn == "idtmod" && e->args.size() >= 3u) {
                            const double modulus = std::abs(arg_d(2, 1.0));
                            const double offset = (e->args.size() >= 4u) ? arg_d(3, 0.0) : 0.0;
                            if (modulus > 0.0) {
                                double m = std::fmod(y - offset, modulus);
                                if (m < 0.0) m += modulus;
                                y = offset + m;
                                st.prev_y = y;
                            }
                        }
                        out.rval = y;
                        return out;
                    }
                    if (fn == "laplace_nd") {
                        const double x = arg_d(0);
                        double num0 = 1.0, den0 = 1.0, den1 = 0.0, den2 = 0.0;
                        if (e->args.size() >= 2u && e->args[1]->kind == Expr::Kind::ArrayLit && !e->args[1]->args.empty()) {
                            num0 = eval(e->args[1]->args[0].get()).as_double();
                        }
                        if (e->args.size() >= 3u && e->args[2]->kind == Expr::Kind::ArrayLit) {
                            const auto& da = e->args[2]->args;
                            if (da.size() >= 1u) den0 = eval(da[0].get()).as_double();
                            if (da.size() >= 2u) den1 = eval(da[1].get()).as_double();
                            if (da.size() >= 3u) den2 = eval(da[2].get()).as_double();
                        }
                        const double dc_gain = (std::abs(den0) > 1.0e-30) ? (num0 / den0) : 0.0;
                        if (!is_tran || !st.initialized || dt <= 0.0) {
                            st.initialized = true;
                            st.prev_x = x;
                            st.prev_y = x * dc_gain;
                            st.x1 = x; st.x2 = x;
                            st.y1 = st.prev_y; st.y2 = st.prev_y;
                            out.rval = st.prev_y;
                            return out;
                        }
                        double y = x * dc_gain;
                        if (std::abs(den2) > 1.0e-30) {
                            /* Bilinear 2nd-order companion update for num0 / (den0 + den1*s + den2*s^2). */
                            const double c = 2.0 / dt;
                            const double a0 = den0 + den1 * c + den2 * c * c;
                            const double a1 = 2.0 * den0 - 2.0 * den2 * c * c;
                            const double a2 = den0 - den1 * c + den2 * c * c;
                            if (std::abs(a0) > 1.0e-30) {
                                y = (num0 * (x + 2.0 * st.x1 + st.x2) - a1 * st.y1 - a2 * st.y2) / a0;
                            }
                        } else if (std::abs(den1) > 1.0e-30) {
                            const double c = 2.0 / dt;
                            const double a0 = den0 + den1 * c;
                            const double a1 = den0 - den1 * c;
                            if (std::abs(a0) > 1.0e-30) {
                                y = (num0 * (x + st.x1) - a1 * st.y1) / a0;
                            }
                        }
                        st.x2 = st.x1; st.x1 = x;
                        st.y2 = st.y1; st.y1 = y;
                        st.prev_x = x; st.prev_y = y;
                        out.rval = y;
                        return out;
                    }
                }
                if (!e->args.empty()) {
                    out.rval = arg_d(0);
                }
                return out;
            }
        }
        return out;
    }

    std::uint64_t read_var_or_port(const std::string& name) const noexcept {
        const std::string low = to_lower_str(name);
        if (auto it = vars.find(low); it != vars.end()) return it->second.uval;
        return read_port_bits(name);
    }

    double read_port_voltage(const std::string& name) const noexcept {
        const std::string low = to_lower_str(name);
        for (const auto& fb : mod->flat_ports) {
            if (to_lower_str(fb.base_name) == low && fb.bit_index == -1) {
                return (fb.flat_idx < port_v.size()) ? port_v[fb.flat_idx] : 0.0;
            }
        }
        if (internal_elec_v != nullptr) {
            for (std::size_t i = 0u; i < mod->internal_elec.size() && i < internal_elec_v->size(); ++i) {
                if (to_lower_str(mod->internal_elec[i]) == low) {
                    return (*internal_elec_v)[i];
                }
            }
        }
        return 0.0;
    }
};

/* ==================== Stratified Initial-Block Scheduler ==================== */

std::vector<DigitalSnapshot> presimulate_initials(
    const VamsModuleDef& mod,
    const std::unordered_map<std::string, Val>& init_vars,
    const std::unordered_map<std::string, std::string>& str_params) {
    struct Frame {
        std::vector<const Stmt*> seq;
        std::size_t idx{0u};
        const Stmt* repeat_stmt{nullptr};
    };
    struct PendingNba {
        std::string target;
        Val value;
    };
    struct Waiter {
        std::string sig;
        bool posedge{false};
        bool negedge{false};
        std::string target;
        Val value;
    };

    EvalEnv env{};
    env.mod = &mod;
    env.vars = init_vars;
    env.str_params = str_params;

    double now_s = 0.0;
    std::deque<std::vector<Frame>> active_q;
    std::deque<std::vector<Frame>> inactive_q;
    std::deque<PendingNba> event_nba_q;
    std::vector<std::pair<double, PendingNba>> timed_nba_q;
    std::vector<std::pair<double, std::vector<Frame>>> future_active_q;
    std::vector<Waiter> waiters;

    std::vector<DigitalSnapshot> timeline;
    auto record_snapshot = [&](double t) {
        if (!timeline.empty() && std::abs(timeline.back().time_s - t) <= 1.0e-18) {
            timeline.back().vars = env.vars;
        } else {
            timeline.push_back(DigitalSnapshot{t, env.vars});
        }
    };
    record_snapshot(0.0);

    for (const auto& st : mod.initials) {
        if (!st) continue;
        std::vector<Frame> stk;
        stk.push_back(Frame{{st.get()}, 0u, nullptr});
        active_q.push_back(std::move(stk));
    }
    for (const auto& ab : mod.always_blocks) {
        if (!ab || ab->kind == Stmt::Kind::EventCtrl) continue;
        std::vector<Frame> stk;
        stk.push_back(Frame{{ab.get()}, 0u, ab.get()});
        active_q.push_back(std::move(stk));
    }

    auto assign_var = [&](const std::string& name, const Val& rhs) {
        const std::string low = to_lower_str(name);
        Val old_v{};
        bool had = false;
        if (auto it = env.vars.find(low); it != env.vars.end()) {
            old_v = it->second;
            had = true;
            Val nv = rhs;
            if (old_v.is_real) {
                nv.is_real = true;
                nv.rval = rhs.as_double();
            } else {
                nv.is_real = false;
                nv.width = old_v.width;
                nv.uval = mask_width(rhs.is_real ? static_cast<std::uint64_t>(std::max(0.0, rhs.rval)) : rhs.uval, old_v.width);
                nv.rval = static_cast<double>(nv.uval);
            }
            it->second = std::move(nv);
        } else {
            env.vars[low] = rhs;
        }
        const Val& new_v = env.vars[low];
        if (had) {
            const bool old_b = old_v.as_bool();
            const bool new_b = new_v.as_bool();
            if (old_b != new_b) {
                std::vector<Waiter> keep;
                for (auto& w : waiters) {
                    const bool match = (to_lower_str(w.sig) == low) &&
                                       ((w.posedge && !old_b && new_b) || (w.negedge && old_b && !new_b));
                    if (match) {
                        event_nba_q.push_back(PendingNba{w.target, w.value});
                    } else {
                        keep.push_back(std::move(w));
                    }
                }
                waiters.swap(keep);
            }
        }
    };

    auto apply_assign_stmt = [&](const Stmt* st, const Val& rhs) {
        if (!st->lhs_concat.empty()) {
            const std::size_t nc = st->lhs_concat.size();
            for (std::size_t bi = 0u; bi < nc; ++bi) {
                Val bv{}; bv.width = 1u;
                bv.uval = (rhs.uval >> (nc - 1u - bi)) & std::uint64_t{1};
                bv.rval = static_cast<double>(bv.uval);
                assign_var(st->lhs_concat[bi], bv);
            }
        } else if (st->lhs_bit_expr) {
            const std::string low = to_lower_str(st->lhs);
            const int bidx = static_cast<int>(std::llround(env.eval(st->lhs_bit_expr.get()).as_double()));
            const auto vit = mod.vars.find(low);
            if (vit != mod.vars.end() && vit->second.is_array) {
                assign_var(low + "[" + std::to_string(bidx) + "]", rhs);
            } else {
                Val cur_v = env.vars.contains(low) ? env.vars[low] : Val{};
                if (bidx >= 0 && bidx < 64) {
                    const std::uint64_t m = std::uint64_t{1} << static_cast<unsigned>(bidx);
                    if (rhs.as_bool()) cur_v.uval |= m; else cur_v.uval &= ~m;
                    cur_v.rval = static_cast<double>(cur_v.uval);
                    assign_var(st->lhs, cur_v);
                }
            }
        } else {
            assign_var(st->lhs, rhs);
        }
    };

    std::size_t zero_delay_loops = 0u;
    auto run_stmt_step = [&](std::vector<Frame>& stk, const Stmt* st, bool& yielded) {
        switch (st->kind) {
            case Stmt::Kind::Block: {
                std::vector<const Stmt*> children;
                children.reserve(st->body.size());
                for (const auto& c : st->body) {
                    if (c) children.push_back(c.get());
                }
                if (!children.empty()) stk.push_back(Frame{std::move(children), 0u, nullptr});
                break;
            }
            case Stmt::Kind::Delay: {
                const double dv = st->delay_expr ? env.eval(st->delay_expr.get()).as_double() : st->delay_val;
                const double d_s = dv * mod.time_unit_s;
                if (d_s <= 0.0) {
                    inactive_q.push_back(std::move(stk));
                } else {
                    future_active_q.emplace_back(now_s + d_s, std::move(stk));
                }
                yielded = true;
                break;
            }
            case Stmt::Kind::AssignBlocking: {
                const Val rhs = env.eval(st->expr.get());
                apply_assign_stmt(st, rhs);
                break;
            }
            case Stmt::Kind::AssignNba: {
                const Val rhs = env.eval(st->expr.get());
                if (st->has_event_nba) {
                    waiters.push_back(Waiter{st->nba_event_sig, st->nba_posedge, st->nba_negedge, st->lhs, rhs});
                } else if (st->has_delay) {
                    const double dv = st->delay_expr ? env.eval(st->delay_expr.get()).as_double() : st->delay_val;
                    const double d_s = dv * mod.time_unit_s;
                    timed_nba_q.emplace_back(now_s + d_s, PendingNba{st->lhs, rhs});
                } else {
                    timed_nba_q.emplace_back(now_s, PendingNba{st->lhs, rhs});
                }
                break;
            }
            case Stmt::Kind::If: {
                const bool cond = env.eval(st->expr.get()).as_bool();
                const auto& branch = cond ? st->body : st->else_body;
                if (!branch.empty() && branch[0]) {
                    stk.push_back(Frame{{branch[0].get()}, 0u, nullptr});
                }
                break;
            }
            case Stmt::Kind::For: {
                if (st->for_init) {
                    const Val irhs = env.eval(st->for_init->expr.get());
                    apply_assign_stmt(st->for_init.get(), irhs);
                }
                int budget = 256;
                while (budget-- > 0 && (!st->expr || env.eval(st->expr.get()).as_bool())) {
                    for (const auto& c : st->body) {
                        if (!c) continue;
                        if (c->kind == Stmt::Kind::AssignBlocking) {
                            apply_assign_stmt(c.get(), env.eval(c->expr.get()));
                        } else if (c->kind == Stmt::Kind::If) {
                            const bool cond = env.eval(c->expr.get()).as_bool();
                            const auto& br = cond ? c->body : c->else_body;
                            if (!br.empty() && br[0] && br[0]->kind == Stmt::Kind::AssignBlocking) {
                                apply_assign_stmt(br[0].get(), env.eval(br[0]->expr.get()));
                            }
                        }
                    }
                    if (st->for_step && st->for_step->kind == Stmt::Kind::AssignBlocking) {
                        apply_assign_stmt(st->for_step.get(), env.eval(st->for_step->expr.get()));
                    }
                }
                break;
            }
            case Stmt::Kind::While: {
                if ((!st->expr || env.eval(st->expr.get()).as_bool()) && !st->body.empty() && st->body[0] &&
                    ++zero_delay_loops < 1000u) {
                    stk.push_back(Frame{{st}, 0u, nullptr});
                    stk.push_back(Frame{{st->body[0].get()}, 0u, nullptr});
                }
                break;
            }
            case Stmt::Kind::Forever: {
                if (!st->body.empty() && st->body[0] && ++zero_delay_loops < 1000u) {
                    stk.push_back(Frame{{st}, 0u, nullptr});
                    stk.push_back(Frame{{st->body[0].get()}, 0u, nullptr});
                }
                break;
            }
            case Stmt::Kind::Case: {
                std::uint32_t ctx_w = env.self_width(st->expr.get());
                for (const auto& [labels, _] : st->case_items) {
                    for (const auto& le : labels) {
                        ctx_w = std::max(ctx_w, env.self_width(le.get()));
                    }
                }
                const Val sel = env.eval(st->expr.get(), ctx_w);
                const Stmt* matched = st->default_stmt.get();
                for (const auto& [labels, body_st] : st->case_items) {
                    bool hit = false;
                    for (const auto& le : labels) {
                        const Val lv = env.eval(le.get(), ctx_w);
                        if (mask_width(sel.uval, ctx_w) == mask_width(lv.uval, ctx_w)) {
                            hit = true;
                            break;
                        }
                    }
                    if (hit) {
                        matched = body_st.get();
                        break;
                    }
                }
                if (matched) stk.push_back(Frame{{matched}, 0u, nullptr});
                break;
            }
            case Stmt::Kind::TaskCall: {
                const auto tit = mod.tasks.find(to_lower_str(st->task_name));
                if (tit != mod.tasks.end() && tit->second.body) {
                    const auto& td = tit->second;
                    for (std::size_t ai = 0u; ai < td.param_names.size() && ai < st->task_args.size(); ++ai) {
                        assign_var(td.param_names[ai], env.eval(st->task_args[ai].get()));
                    }
                    stk.push_back(Frame{{td.body.get()}, 0u, nullptr});
                }
                break;
            }
            default:
                break;
        }
    };

    const std::size_t max_guards = mod.has_periodic_always ? 1000u : 10000u;
    for (std::size_t guard = 0u; guard < max_guards; ++guard) {
        env.abstime = now_s;
        while (!active_q.empty() || !inactive_q.empty() || !event_nba_q.empty() ||
               std::any_of(timed_nba_q.begin(), timed_nba_q.end(),
                           [now_s](const auto& p) { return p.first <= now_s + 1.0e-18; })) {
            /* 1. Active region */
            while (!active_q.empty()) {
                auto stk = std::move(active_q.front());
                active_q.pop_front();
                const Stmt* repeat_root = (!stk.empty()) ? stk.front().repeat_stmt : nullptr;
                bool yielded = false;
                while (!stk.empty() && !yielded) {
                    auto& top = stk.back();
                    if (top.idx >= top.seq.size()) {
                        stk.pop_back();
                        continue;
                    }
                    const Stmt* st = top.seq[top.idx++];
                    run_stmt_step(stk, st, yielded);
                }
                if (!yielded && repeat_root != nullptr && ++zero_delay_loops < 1000u && now_s <= 1.0) {
                    std::vector<Frame> rstk;
                    rstk.push_back(Frame{{repeat_root}, 0u, repeat_root});
                    future_active_q.emplace_back(now_s + 1.0e-12, std::move(rstk));
                }
            }
            /* 2. Inactive (#0) region */
            if (!inactive_q.empty()) {
                while (!inactive_q.empty()) {
                    active_q.push_back(std::move(inactive_q.front()));
                    inactive_q.pop_front();
                }
                continue;
            }
            /* 3. Event-triggered NBAs execute BEFORE timed NBAs in the same slot (IEEE 1364 / dnbainactive contract). */
            if (!event_nba_q.empty()) {
                while (!event_nba_q.empty()) {
                    PendingNba p = std::move(event_nba_q.front());
                    event_nba_q.pop_front();
                    assign_var(p.target, p.value);
                }
                continue;
            }
            /* 4. Timed NBAs at now_s in FIFO order. */
            bool ran_timed = false;
            std::vector<std::pair<double, PendingNba>> remaining_timed;
            for (auto& item : timed_nba_q) {
                if (item.first <= now_s + 1.0e-18) {
                    assign_var(item.second.target, item.second.value);
                    ran_timed = true;
                } else {
                    remaining_timed.push_back(std::move(item));
                }
            }
            timed_nba_q.swap(remaining_timed);
            if (!ran_timed) break;
        }
        record_snapshot(now_s);

        /* Advance to earliest future scheduled event. */
        double next_t = std::numeric_limits<double>::infinity();
        for (const auto& [t, _] : future_active_q) next_t = std::min(next_t, t);
        for (const auto& [t, _] : timed_nba_q) next_t = std::min(next_t, t);
        if (!std::isfinite(next_t) || (mod.has_periodic_always && next_t > 1.0)) break;
        now_s = next_t;
        std::vector<std::pair<double, std::vector<Frame>>> rem_fut;
        for (auto& item : future_active_q) {
            if (item.first <= now_s + 1.0e-18) {
                active_q.push_back(std::move(item.second));
            } else {
                rem_fut.push_back(std::move(item));
            }
        }
        future_active_q.swap(rem_fut);
    }

    return timeline;
}

std::unordered_map<std::string, Val> build_initial_vars(
    const VamsModuleDef& mod,
    const core::VamsInstanceSpec& spec,
    std::unordered_map<std::string, std::string>& out_str_params) {
    out_str_params.clear();
    std::unordered_map<std::string, double> num_ovr;
    for (const auto& [k, v] : spec.num_params) num_ovr[to_lower_str(k)] = v;
    std::unordered_map<std::string, std::string> str_ovr;
    for (const auto& [k, v] : spec.str_params) str_ovr[to_lower_str(k)] = v;

    std::unordered_map<std::string, Val> vars;
    EvalEnv env{};
    env.mod = &mod;
    env.vdd_volts = spec.vdd_volts;

    for (const auto& key : mod.var_order) {
        const auto& vd = mod.vars.at(key);
        if (vd.type == VarDecl::Type::ParamStr) {
            out_str_params[key] = str_ovr.contains(key) ? str_ovr.at(key) : vd.init_str;
            continue;
        }
        Val v{};
        if (vd.type == VarDecl::Type::Real || vd.type == VarDecl::Type::ParamReal) {
            v.is_real = true;
            v.width = 64u;
            if (vd.type == VarDecl::Type::ParamReal && num_ovr.contains(key)) {
                v.rval = num_ovr.at(key);
            } else if (vd.init_expr) {
                v.rval = env.eval(vd.init_expr.get()).as_double();
            }
        } else {
            v.is_real = false;
            v.width = (vd.type == VarDecl::Type::Integer || vd.type == VarDecl::Type::ParamInt) ? 32u : vd.width;
            if (vd.type == VarDecl::Type::ParamInt && num_ovr.contains(key)) {
                v.uval = mask_width(static_cast<std::uint64_t>(std::max(0.0, num_ovr.at(key))), v.width);
            } else if (vd.init_expr) {
                const Val ev = env.eval(vd.init_expr.get(), v.width);
                v.uval = mask_width(ev.uval, v.width);
            }
            v.rval = static_cast<double>(v.uval);
        }
        if (vd.is_array) {
            const int lo = vd.arr_lo;
            const int hi = vd.arr_hi;
            const int count = std::min(4096, std::max(0, hi - lo + 1));
            for (int idx = 0; idx < count; ++idx) {
                const std::string elem_key = key + "[" + std::to_string(lo + idx) + "]";
                vars[elem_key] = v;
                env.vars[elem_key] = v;
            }
        }
        vars[key] = v;
        env.vars[key] = v;
    }
    return vars;
}

std::string format_display(const std::vector<std::unique_ptr<Expr>>& args, const EvalEnv& env) {
    if (args.empty()) return "\n";
    const Val v0 = env.eval(args[0].get());
    if (!v0.is_str) {
        std::ostringstream os;
        os << v0.as_double() << "\n";
        return os.str();
    }
    const std::string& fmt = v0.sval;
    std::ostringstream os;
    std::size_t aidx = 1u;
    for (std::size_t i = 0u; i < fmt.size(); ++i) {
        if (fmt[i] == '%' && i + 1u < fmt.size() && aidx < args.size()) {
            const char spec = fmt[++i];
            if (spec == '%') {
                os << '%';
                continue;
            }
            const Val av = env.eval(args[aidx++].get());
            if (spec == 's' || spec == 'S') {
                os << (av.is_str ? av.sval : std::to_string(av.as_double()));
            } else if (spec == 'd' || spec == 'D') {
                os << static_cast<std::int64_t>(std::llround(av.as_double()));
            } else {
                os << av.as_double();
            }
        } else {
            os << fmt[i];
        }
    }
    os << "\n";
    return os.str();
}

/* ==================== DAE Device Implementation ==================== */

class VamsDevice final : public Device {
public:
    VamsDevice(
        std::shared_ptr<const VamsModuleDef> mod,
        core::VamsInstanceSpec spec,
        std::vector<std::optional<UnknownId>> port_unks,
        std::vector<UnknownId> branch_unks)
        : mod_(std::move(mod)),
          spec_(std::move(spec)),
          port_unks_(std::move(port_unks)),
          branch_unks_(std::move(branch_unks)) {
        desc_.kind_id = "vams." + to_lower_str(mod_->name);
        desc_.display_name = "Verilog-AMS Module (" + mod_->name + ")";
        for (const auto& fb : mod_->flat_ports) {
            std::string pn = fb.base_name;
            if (fb.bit_index >= 0) pn += "[" + std::to_string(fb.bit_index) + "]";
            desc_.pins.push_back({pn, fb.is_output ? "output" : "port"});
        }
        init_vars_ = build_initial_vars(*mod_, spec_, str_params_);
        timeline_ = presimulate_initials(*mod_, init_vars_, str_params_);
        reset_history();
    }

    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }

    static void record_stencil(
        const VamsModuleDef& mod,
        std::span<const std::optional<UnknownId>> port_unks,
        std::span<const UnknownId> branch_unks,
        std::vector<std::pair<std::uint32_t, std::uint32_t>>& coords) {
        auto add_opt = [&](std::optional<UnknownId> r, std::optional<UnknownId> c) {
            if (r.has_value() && c.has_value()) coords.emplace_back(r->value, c->value);
        };
        for (std::size_t bi = 0u; bi < mod.branches.size() && bi < branch_unks.size(); ++bi) {
            const auto& bd = mod.branches[bi];
            const UnknownId br = branch_unks[bi];
            const std::optional<UnknownId> p = (bd.port_p < port_unks.size()) ? port_unks[bd.port_p] : std::nullopt;
            const std::optional<UnknownId> n = (bd.port_n.has_value() && *bd.port_n < port_unks.size())
                                                   ? port_unks[*bd.port_n]
                                                   : std::nullopt;
            add_opt(p, br);
            add_opt(n, br);
            add_opt(br, p);
            add_opt(br, n);
            for (const auto& pu : port_unks) {
                add_opt(br, pu);
            }
        }
    }

    Diagnostic bind_slots(const core::CscPattern& pat) override {
        br_slots_.resize(branch_unks_.size());
        for (std::size_t bi = 0u; bi < mod_->branches.size() && bi < branch_unks_.size(); ++bi) {
            const auto& bd = mod_->branches[bi];
            const UnknownId br = branch_unks_[bi];
            const std::optional<UnknownId> p = (bd.port_p < port_unks_.size()) ? port_unks_[bd.port_p] : std::nullopt;
            const std::optional<UnknownId> n = (bd.port_n.has_value() && *bd.port_n < port_unks_.size())
                                                   ? port_unks_[*bd.port_n]
                                                   : std::nullopt;
            BranchSlots bs{};
            if (p.has_value()) {
                core::SlotId s{};
                if (pat.find_slot(p->value, br.value, s)) bs.p_br = s;
                if (pat.find_slot(br.value, p->value, s)) bs.br_p = s;
            }
            if (n.has_value()) {
                core::SlotId s{};
                if (pat.find_slot(n->value, br.value, s)) bs.n_br = s;
                if (pat.find_slot(br.value, n->value, s)) bs.br_n = s;
            }
            br_slots_[bi] = bs;
        }
        return Diagnostic::success();
    }

    Diagnostic evaluate(const EvalContext& ctx, StampTarget& target) override {
        const std::size_t n_ports = mod_->flat_ports.size();
        std::vector<double> port_v(n_ports, 0.0);
        for (std::size_t i = 0u; i < n_ports && i < port_unks_.size(); ++i) {
            if (port_unks_[i].has_value() && port_unks_[i]->value < ctx.x.size()) {
                port_v[i] = ctx.x[port_unks_[i]->value];
            }
        }

        State next = committed_;
        next.pending_stdout.clear();
        next.pending_stderr.clear();
        next.fatal_message.clear();
        if (next.internal_elec_v.size() != mod_->internal_elec.size()) {
            next.internal_elec_v.assign(mod_->internal_elec.size(), 0.0);
        }
        if (next.op_states.size() != mod_->analog_op_count) {
            next.op_states.assign(mod_->analog_op_count, AnalogOpState{});
        }
        if (next.absdelta_init.size() != mod_->absdelta_count) {
            next.absdelta_last.assign(mod_->absdelta_count, 0.0);
            next.absdelta_init.assign(mod_->absdelta_count, false);
        }

        /* Overlay pre-simulated digital initial-block / periodic always# state at ctx.time_s. */
        const std::size_t idx_prev = snapshot_index_at(committed_.last_time);
        const std::size_t idx_curr = snapshot_index_at(ctx.time_s);
        static const DigitalSnapshot kEmptySnap{};
        const auto& snap_prev = timeline_.empty() ? kEmptySnap : timeline_[idx_prev];
        const auto& snap_curr = timeline_.empty() ? kEmptySnap : timeline_[idx_curr];
        std::unordered_set<std::string> digital_changed;
        for (const auto& [k, v] : snap_curr.vars) {
            const auto vit = mod_->vars.find(k);
            const bool is_dig_or_periodic =
                vit != mod_->vars.end() &&
                (vit->second.type == VarDecl::Type::Reg || vit->second.type == VarDecl::Type::Wire ||
                 (mod_->has_periodic_always &&
                  (vit->second.type == VarDecl::Type::Integer || vit->second.type == VarDecl::Type::Real)));
            bool changed_in_timeline = false;
            if (ctx.time_s > committed_.last_time) {
                auto it_old = snap_prev.vars.find(k);
                const std::uint64_t old_u = (it_old != snap_prev.vars.end()) ? it_old->second.uval : 0u;
                const double old_r = (it_old != snap_prev.vars.end()) ? it_old->second.rval : 0.0;
                if (it_old == snap_prev.vars.end() || old_u != v.uval || (v.is_real && old_r != v.rval)) {
                    changed_in_timeline = true;
                } else if (!timeline_.empty() && idx_curr > idx_prev) {
                    for (std::size_t si = idx_prev + 1u; si <= idx_curr; ++si) {
                        const auto& sn = timeline_[si];
                        auto it_s = sn.vars.find(k);
                        if (it_s != sn.vars.end() &&
                            (it_s->second.uval != old_u || (v.is_real && it_s->second.rval != old_r))) {
                            changed_in_timeline = true;
                            break;
                        }
                    }
                }
            }
            if (changed_in_timeline && is_dig_or_periodic) {
                digital_changed.insert(k);
            }
            /* Only overlay when timeline changed this variable (or on first/missing initialization) so always-block updates persist. */
            if (changed_in_timeline || (is_dig_or_periodic && (committed_.last_time < 0.0 || !next.vars.contains(k)))) {
                next.vars[k] = v;
            }
        }

        const bool is_tran = (ctx.mode == AnalysisMode::Transient);
        EvalEnv env{};
        env.mod = mod_.get();
        env.vars = next.vars;
        env.str_params = str_params_;
        env.port_v = port_v;
        env.vdd_volts = spec_.vdd_volts;
        env.abstime = ctx.time_s;
        env.prev_time_s = (committed_.last_time >= 0.0) ? committed_.last_time : ctx.time_s;
        env.is_tran = is_tran;
        env.cross_states = &next.cross_states;
        env.internal_elec_v = &next.internal_elec_v;
        env.op_states = &next.op_states;

        /* Track port digital transitions and flush due NBAs for event-driven always blocks. */
        if (is_tran && !mod_->always_blocks.empty()) {
            const double thresh = 0.5 * spec_.vdd_volts;
            std::unordered_map<std::string, bool> curr_port_bits;
            std::unordered_set<std::string> posedge_sigs;
            std::unordered_set<std::string> negedge_sigs;
            std::unordered_set<std::string> anychange_sigs = digital_changed;
            for (const auto& fb : mod_->flat_ports) {
                const std::string low = to_lower_str(fb.base_name);
                const bool bit = (fb.flat_idx < port_v.size()) && (port_v[fb.flat_idx] >= thresh);
                curr_port_bits[low] = bit;
                auto pit = committed_.prev_port_bits.find(low);
                const bool old_bit = (pit != committed_.prev_port_bits.end()) ? pit->second : bit;
                if (!old_bit && bit) { posedge_sigs.insert(low); anychange_sigs.insert(low); }
                if (old_bit && !bit) { negedge_sigs.insert(low); anychange_sigs.insert(low); }
            }
            for (const auto& k : digital_changed) {
                auto oit = committed_.vars.find(k);
                auto nit = env.vars.find(k);
                const bool old_b = (oit != committed_.vars.end()) ? oit->second.as_bool() : false;
                const bool new_b = (nit != env.vars.end()) ? nit->second.as_bool() : false;
                if (!old_b && new_b) posedge_sigs.insert(k);
                if (old_b && !new_b) negedge_sigs.insert(k);
            }

            /* Flush due NBAs scheduled from prior timepoints. */
            std::vector<PendingNba> rem_nbas;
            for (auto& pn : next.pending_nbas) {
                if (pn.due_time_s <= ctx.time_s + 1.0e-18) {
                    const auto old_it = env.vars.find(pn.target);
                    const bool old_b = (old_it != env.vars.end()) ? old_it->second.as_bool() : false;
                    assign_var_in_env(env, pn.target, pn.value);
                    const bool new_b = env.vars[pn.target].as_bool();
                    if (old_b != new_b) {
                        anychange_sigs.insert(pn.target);
                        if (!old_b && new_b) posedge_sigs.insert(pn.target);
                        if (old_b && !new_b) negedge_sigs.insert(pn.target);
                    }
                } else {
                    rem_nbas.push_back(std::move(pn));
                }
            }
            next.pending_nbas.swap(rem_nbas);

            /* Run event-driven always blocks with bounded fixpoint convergence. */
            for (std::size_t iter = 0u; iter < 16u; ++iter) {
                std::unordered_set<std::string> next_pos;
                std::unordered_set<std::string> next_neg;
                std::unordered_set<std::string> next_any;
                bool fired_any = false;
                auto exec_always = [&](auto&& self, const Stmt* st, bool top_level, int& loop_budget) -> void {
                    if (!st || loop_budget <= 0) return;
                    switch (st->kind) {
                        case Stmt::Kind::Block:
                            for (const auto& c : st->body) self(self, c.get(), false, loop_budget);
                            break;
                        case Stmt::Kind::EventCtrl: {
                            if (top_level) {
                                bool hit = st->is_wildcard_event;
                                if (!hit) {
                                    for (const auto& ev : st->events) {
                                        const std::string en = to_lower_str(ev.name);
                                        if (ev.kind == EventAtom::Kind::SignalEdge) {
                                            if (ev.posedge && posedge_sigs.contains(en)) hit = true;
                                            if (ev.negedge && negedge_sigs.contains(en)) hit = true;
                                        } else if (ev.kind == EventAtom::Kind::VarChange) {
                                            if (anychange_sigs.contains(en)) hit = true;
                                        } else if (ev.kind == EventAtom::Kind::AbsDelta && ev.absdelta_site_id >= 0 &&
                                                   static_cast<std::size_t>(ev.absdelta_site_id) < next.absdelta_init.size() &&
                                                   ev.arg0 && ev.arg1) {
                                            const std::size_t aid = static_cast<std::size_t>(ev.absdelta_site_id);
                                            const double cur_v = env.eval(ev.arg0.get()).as_double();
                                            const double tol = std::max(1.0e-12, env.eval(ev.arg1.get()).as_double());
                                            if (!next.absdelta_init[aid] || std::abs(cur_v - next.absdelta_last[aid]) >= tol) {
                                                hit = true;
                                                next.absdelta_last[aid] = cur_v;
                                                next.absdelta_init[aid] = true;
                                            }
                                        }
                                    }
                                }
                                if (hit) {
                                    fired_any = true;
                                    for (const auto& c : st->body) self(self, c.get(), false, loop_budget);
                                }
                            }
                            break;
                        }
                        case Stmt::Kind::AssignBlocking: {
                            const Val rhs = env.eval(st->expr.get());
                            if (!st->lhs_concat.empty()) {
                                const std::size_t nc = st->lhs_concat.size();
                                for (std::size_t bi = 0u; bi < nc; ++bi) {
                                    const std::string lk = to_lower_str(st->lhs_concat[bi]);
                                    const std::uint64_t bit_v = (rhs.uval >> (nc - 1u - bi)) & std::uint64_t{1};
                                    Val bv{}; bv.width = 1u; bv.uval = bit_v; bv.rval = static_cast<double>(bit_v);
                                    assign_var_in_env(env, lk, bv);
                                    next_any.insert(lk);
                                }
                            } else if (st->lhs_bit_expr) {
                                const std::string lk = to_lower_str(st->lhs);
                                const int bidx = static_cast<int>(std::llround(env.eval(st->lhs_bit_expr.get()).as_double()));
                                const auto vit = mod_->vars.find(lk);
                                if (vit != mod_->vars.end() && vit->second.is_array) {
                                    assign_var_in_env(env, lk + "[" + std::to_string(bidx) + "]", rhs);
                                    next_any.insert(lk);
                                } else {
                                    Val cur_v = env.vars.contains(lk) ? env.vars[lk] : Val{};
                                    if (bidx >= 0 && bidx < 64) {
                                        const std::uint64_t mask = std::uint64_t{1} << static_cast<unsigned>(bidx);
                                        if (rhs.as_bool()) cur_v.uval |= mask; else cur_v.uval &= ~mask;
                                        cur_v.rval = static_cast<double>(cur_v.uval);
                                        assign_var_in_env(env, lk, cur_v);
                                        next_any.insert(lk);
                                    }
                                }
                            } else {
                                const std::string lk = to_lower_str(st->lhs);
                                const bool old_b = env.vars.contains(lk) ? env.vars[lk].as_bool() : false;
                                assign_var_in_env(env, lk, rhs);
                                const bool new_b = env.vars[lk].as_bool();
                                next_any.insert(lk);
                                if (!old_b && new_b) next_pos.insert(lk);
                                if (old_b && !new_b) next_neg.insert(lk);
                            }
                            break;
                        }
                        case Stmt::Kind::AssignNba: {
                            const Val rhs = env.eval(st->expr.get());
                            const double d_s = st->has_delay
                                ? (st->delay_expr ? env.eval(st->delay_expr.get()).as_double() : st->delay_val) * mod_->time_unit_s
                                : 0.0;
                            if (!st->lhs_concat.empty()) {
                                const std::size_t nc = st->lhs_concat.size();
                                for (std::size_t bi = 0u; bi < nc; ++bi) {
                                    Val bv{}; bv.width = 1u;
                                    bv.uval = (rhs.uval >> (nc - 1u - bi)) & std::uint64_t{1};
                                    bv.rval = static_cast<double>(bv.uval);
                                    next.pending_nbas.push_back(PendingNba{to_lower_str(st->lhs_concat[bi]), bv, ctx.time_s + std::max(0.0, d_s)});
                                }
                            } else {
                                next.pending_nbas.push_back(PendingNba{to_lower_str(st->lhs), rhs, ctx.time_s + std::max(0.0, d_s)});
                            }
                            break;
                        }
                        case Stmt::Kind::If: {
                            const bool cond = env.eval(st->expr.get()).as_bool();
                            const auto& br = cond ? st->body : st->else_body;
                            for (const auto& c : br) self(self, c.get(), false, loop_budget);
                            break;
                        }
                        case Stmt::Kind::Case: {
                            std::uint32_t ctx_w = env.self_width(st->expr.get());
                            for (const auto& [labels, _] : st->case_items) {
                                for (const auto& le : labels) ctx_w = std::max(ctx_w, env.self_width(le.get()));
                            }
                            const Val sel = env.eval(st->expr.get(), ctx_w);
                            const Stmt* matched = st->default_stmt.get();
                            for (const auto& [labels, body_st] : st->case_items) {
                                for (const auto& le : labels) {
                                    const Val lv = env.eval(le.get(), ctx_w);
                                    if (mask_width(sel.uval, ctx_w) == mask_width(lv.uval, ctx_w)) {
                                        matched = body_st.get();
                                        break;
                                    }
                                }
                                if (matched != st->default_stmt.get()) break;
                            }
                            if (matched) self(self, matched, false, loop_budget);
                            break;
                        }
                        case Stmt::Kind::For: {
                            if (st->for_init) self(self, st->for_init.get(), false, loop_budget);
                            while (loop_budget-- > 0 && (!st->expr || env.eval(st->expr.get()).as_bool())) {
                                for (const auto& c : st->body) self(self, c.get(), false, loop_budget);
                                if (st->for_step) self(self, st->for_step.get(), false, loop_budget);
                            }
                            break;
                        }
                        case Stmt::Kind::While: {
                            while (loop_budget-- > 0 && (!st->expr || env.eval(st->expr.get()).as_bool())) {
                                for (const auto& c : st->body) self(self, c.get(), false, loop_budget);
                            }
                            break;
                        }
                        case Stmt::Kind::TaskCall: {
                            const auto tit = mod_->tasks.find(to_lower_str(st->task_name));
                            if (tit != mod_->tasks.end() && tit->second.body) {
                                const auto& td = tit->second;
                                for (std::size_t ai = 0u; ai < td.param_names.size() && ai < st->task_args.size(); ++ai) {
                                    assign_var_in_env(env, to_lower_str(td.param_names[ai]), env.eval(st->task_args[ai].get()));
                                }
                                self(self, td.body.get(), false, loop_budget);
                            }
                            break;
                        }
                        default:
                            break;
                    }
                };
                if (iter == 0u || !posedge_sigs.empty() || !negedge_sigs.empty() || !anychange_sigs.empty()) {
                    for (const auto& ab : mod_->always_blocks) {
                        if (ab && ab->kind == Stmt::Kind::EventCtrl) {
                            int budget = 512;
                            exec_always(exec_always, ab.get(), true, budget);
                        }
                    }
                }
                /* Apply zero-delay NBAs produced by this iteration immediately. */
                std::vector<PendingNba> still_pending;
                for (auto& pn : next.pending_nbas) {
                    if (pn.due_time_s <= ctx.time_s + 1.0e-18) {
                        const auto oit = env.vars.find(pn.target);
                        const bool old_b = (oit != env.vars.end()) ? oit->second.as_bool() : false;
                        assign_var_in_env(env, pn.target, pn.value);
                        const bool new_b = env.vars[pn.target].as_bool();
                        next_any.insert(pn.target);
                        if (!old_b && new_b) next_pos.insert(pn.target);
                        if (old_b && !new_b) next_neg.insert(pn.target);
                    } else {
                        still_pending.push_back(std::move(pn));
                    }
                }
                next.pending_nbas.swap(still_pending);
                if (!fired_any || (next_pos.empty() && next_neg.empty() && next_any.empty())) break;
                posedge_sigs = std::move(next_pos);
                negedge_sigs = std::move(next_neg);
                anychange_sigs = std::move(next_any);
            }
            next.prev_port_bits = std::move(curr_port_bits);
        }

        /* Continuous digital / wreal assign statements (e.g. assign q = {d[1:0], d[2]}; or assign y = y0;). */
        std::unordered_map<std::string, double> v_contribs;
        std::unordered_map<std::string, double> i_contribs;
        for (const auto& as : mod_->assigns) {
            const Val rv = env.eval(as.rhs.get());
            const std::string low = to_lower_str(as.lhs);
            bool drove_port = false;
            std::size_t bit_pos = 0u;
            std::size_t width = 0u;
            for (const auto& fb : mod_->flat_ports) {
                if (to_lower_str(fb.base_name) == low) ++width;
            }
            for (const auto& fb : mod_->flat_ports) {
                if (to_lower_str(fb.base_name) == low && fb.is_output) {
                    if (fb.is_wreal) {
                        v_contribs["dout:" + std::to_string(fb.flat_idx)] = rv.as_double();
                        drove_port = true;
                    } else if (!fb.is_electrical) {
                        const std::size_t shift = (width > bit_pos) ? (width - 1u - bit_pos) : 0u;
                        const bool high = ((rv.uval >> shift) & std::uint64_t{1}) != 0u;
                        v_contribs["dout:" + std::to_string(fb.flat_idx)] = high ? spec_.vdd_volts : 0.0;
                        drove_port = true;
                        ++bit_pos;
                    }
                }
            }
            if (!drove_port) {
                assign_var_in_env(env, low, rv);
            }
        }

        /* Execute analog statements with transactional cross/timer/initial_step tracking. */
        std::vector<bool> cross_fired(mod_->cross_sites.size(), false);
        if (is_tran) {
            for (std::size_t ci = 0u; ci < mod_->cross_sites.size(); ++ci) {
                const auto& site = mod_->cross_sites[ci];
                auto& cs = next.cross_states[ci];
                const double val = env.eval(site.expr.get()).as_double();
                constexpr double kZeroTol = 1.0e-12;
                if (!cs.initialized) {
                    cs.initialized = true;
                    cs.prev_val = val;
                    cs.prev_time = ctx.time_s;
                    if (std::abs(val) > kZeroTol) {
                        cs.has_nonzero = true;
                        cs.last_nz_val = val;
                    }
                    continue;
                }
                if (std::abs(val) <= kZeroTol) {
                    /* Touching zero records the touch time but must NOT trigger cross(). */
                    if (!cs.touched_zero) {
                        cs.touched_zero = true;
                        cs.touch_time = ctx.time_s;
                    }
                } else {
                    const bool prev_neg = cs.has_nonzero && cs.last_nz_val < -kZeroTol;
                    const bool prev_pos = cs.has_nonzero && cs.last_nz_val > kZeroTol;
                    const bool curr_pos = val > kZeroTol;
                    const bool curr_neg = val < -kZeroTol;
                    const bool rising = prev_neg && curr_pos;
                    const bool falling = prev_pos && curr_neg;
                    const bool match = (site.dir > 0 && rising) ||
                                       (site.dir < 0 && falling) ||
                                       (site.dir == 0 && (rising || falling));
                    if (match) {
                        if (cs.touched_zero) {
                            cs.last_cross_time = cs.touch_time;
                        } else {
                            const double dv = val - cs.prev_val;
                            const double frac = (std::abs(dv) > 0.0) ? std::clamp(-cs.prev_val / dv, 0.0, 1.0) : 0.0;
                            cs.last_cross_time = cs.prev_time + frac * (ctx.time_s - cs.prev_time);
                        }
                        cross_fired[ci] = true;
                    }
                    cs.touched_zero = false;
                    cs.has_nonzero = true;
                    cs.last_nz_val = val;
                }
                cs.prev_val = val;
                cs.prev_time = ctx.time_s;
            }
        }

        const bool initial_fire = is_tran && !committed_.initial_step_done && ctx.time_s <= 1.0e-18;
        auto timer_fired = [&](std::size_t ti) -> bool {
            if (!is_tran || ti >= mod_->timer_sites.size()) return false;
            const auto& td = mod_->timer_sites[ti];
            constexpr double kTimeEps = 1.0e-15;
            if (td.period_s <= 0.0) {
                return (committed_.last_time < td.start_s - kTimeEps) && (ctx.time_s >= td.start_s - kTimeEps);
            }
            if (ctx.time_s < td.start_s - kTimeEps) return false;
            const double k_last = std::floor((committed_.last_time - td.start_s + kTimeEps) / td.period_s);
            const double k_curr = std::floor((ctx.time_s - td.start_s + kTimeEps) / td.period_s);
            return (committed_.last_time < td.start_s - kTimeEps) || (k_curr > k_last);
        };

        auto run_analog_pass = [&](bool emit_tasks) {
            v_contribs.clear();
            i_contribs.clear();
            for (const auto& as : mod_->assigns) {
                const Val rv = env.eval(as.rhs.get());
                const std::string low = to_lower_str(as.lhs);
                std::size_t bit_pos = 0u;
                std::size_t width = 0u;
                for (const auto& fb : mod_->flat_ports) {
                    if (to_lower_str(fb.base_name) == low) ++width;
                }
                for (const auto& fb : mod_->flat_ports) {
                    if (to_lower_str(fb.base_name) == low && fb.is_output) {
                        if (fb.is_wreal) {
                            v_contribs["dout:" + std::to_string(fb.flat_idx)] = rv.as_double();
                        } else if (!fb.is_electrical) {
                            const std::size_t shift = (width > bit_pos) ? (width - 1u - bit_pos) : 0u;
                            const bool high = ((rv.uval >> shift) & std::uint64_t{1}) != 0u;
                            v_contribs["dout:" + std::to_string(fb.flat_idx)] = high ? spec_.vdd_volts : 0.0;
                            ++bit_pos;
                        }
                    }
                }
            }
            /* Drive output reg/wreal ports updated by initial/always blocks when no continuous assign drove them. */
            std::unordered_map<std::string, std::size_t> port_widths;
            std::unordered_map<std::string, std::size_t> port_bit_pos;
            for (const auto& fb : mod_->flat_ports) {
                ++port_widths[to_lower_str(fb.base_name)];
            }
            for (const auto& fb : mod_->flat_ports) {
                const std::string low = to_lower_str(fb.base_name);
                const std::size_t bpos = port_bit_pos[low]++;
                if (!(fb.is_output && (!fb.is_electrical || fb.is_wreal))) continue;
                const std::string dkey = "dout:" + std::to_string(fb.flat_idx);
                if (v_contribs.contains(dkey)) continue;
                const auto vit = env.vars.find(low);
                if (vit == env.vars.end()) continue;
                if (fb.is_wreal) {
                    v_contribs[dkey] = vit->second.as_double();
                } else {
                    const std::size_t width = port_widths[low];
                    const std::size_t shift = (width > bpos) ? (width - 1u - bpos) : 0u;
                    const bool high = ((vit->second.uval >> shift) & std::uint64_t{1}) != 0u;
                    v_contribs[dkey] = high ? spec_.vdd_volts : 0.0;
                }
            }
            const auto saved_ops = next.op_states;
            auto exec_analog = [&](auto&& self, const Stmt* st, int& loop_budget) -> void {
                if (!st || loop_budget <= 0) return;
                switch (st->kind) {
                    case Stmt::Kind::Block:
                        for (const auto& c : st->body) self(self, c.get(), loop_budget);
                        break;
                    case Stmt::Kind::EventCtrl: {
                        bool fired = false;
                        for (const auto& ev : st->events) {
                            if (ev.kind == EventAtom::Kind::InitialStep && initial_fire) fired = true;
                            else if (ev.kind == EventAtom::Kind::Timer && ev.cross_site_id >= 0 &&
                                     timer_fired(static_cast<std::size_t>(ev.cross_site_id))) fired = true;
                            else if (ev.kind == EventAtom::Kind::Cross && ev.cross_site_id >= 0 &&
                                     cross_fired[static_cast<std::size_t>(ev.cross_site_id)]) fired = true;
                            else if (ev.kind == EventAtom::Kind::AbsDelta && ev.absdelta_site_id >= 0 &&
                                     static_cast<std::size_t>(ev.absdelta_site_id) < next.absdelta_init.size() &&
                                     is_tran && ev.arg0 && ev.arg1) {
                                const std::size_t aid = static_cast<std::size_t>(ev.absdelta_site_id);
                                const double cur_v = env.eval(ev.arg0.get()).as_double();
                                const double tol = std::max(1.0e-12, env.eval(ev.arg1.get()).as_double());
                                if (!next.absdelta_init[aid] || std::abs(cur_v - next.absdelta_last[aid]) >= tol) {
                                    fired = true;
                                    if (emit_tasks) {
                                        next.absdelta_last[aid] = cur_v;
                                        next.absdelta_init[aid] = true;
                                    }
                                }
                            } else if (ev.kind == EventAtom::Kind::VarChange &&
                                       digital_changed.contains(to_lower_str(ev.name))) fired = true;
                        }
                        if (fired) {
                            for (const auto& c : st->body) self(self, c.get(), loop_budget);
                        }
                        break;
                    }
                    case Stmt::Kind::AssignBlocking: {
                        const std::string low = to_lower_str(st->lhs);
                        const Val rhs = env.eval(st->expr.get());
                        if (st->lhs_bit_expr) {
                            const auto vit = mod_->vars.find(low);
                            if (vit != mod_->vars.end() && vit->second.is_array) {
                                const int idx = static_cast<int>(std::llround(env.eval(st->lhs_bit_expr.get()).as_double()));
                                assign_var_in_env(env, low + "[" + std::to_string(idx) + "]", rhs);
                                break;
                            }
                        }
                        assign_var_in_env(env, low, rhs);
                        break;
                    }
                    case Stmt::Kind::ContribV: {
                        const std::string key = "v:" + to_lower_str(st->lhs) + ":" + to_lower_str(st->lhs2);
                        v_contribs[key] = env.eval(st->expr.get()).as_double();
                        break;
                    }
                    case Stmt::Kind::ContribI: {
                        const std::string key = to_lower_str(st->lhs) + ":" + to_lower_str(st->lhs2);
                        i_contribs[key] += env.eval(st->expr.get()).as_double();
                        break;
                    }
                    case Stmt::Kind::If: {
                        const bool cond = env.eval(st->expr.get()).as_bool();
                        const auto& branch = cond ? st->body : st->else_body;
                        for (const auto& c : branch) self(self, c.get(), loop_budget);
                        break;
                    }
                    case Stmt::Kind::Case: {
                        std::uint32_t ctx_w = env.self_width(st->expr.get());
                        for (const auto& [labels, _] : st->case_items) {
                            for (const auto& le : labels) ctx_w = std::max(ctx_w, env.self_width(le.get()));
                        }
                        const Val sel = env.eval(st->expr.get(), ctx_w);
                        const Stmt* matched = st->default_stmt.get();
                        for (const auto& [labels, body_st] : st->case_items) {
                            for (const auto& le : labels) {
                                const Val lv = env.eval(le.get(), ctx_w);
                                if (mask_width(sel.uval, ctx_w) == mask_width(lv.uval, ctx_w)) {
                                    matched = body_st.get();
                                    break;
                                }
                            }
                            if (matched != st->default_stmt.get()) break;
                        }
                        if (matched) self(self, matched, loop_budget);
                        break;
                    }
                    case Stmt::Kind::For: {
                        if (st->for_init) self(self, st->for_init.get(), loop_budget);
                        while (loop_budget-- > 0 && (!st->expr || env.eval(st->expr.get()).as_bool())) {
                            for (const auto& c : st->body) self(self, c.get(), loop_budget);
                            if (st->for_step) self(self, st->for_step.get(), loop_budget);
                        }
                        break;
                    }
                    case Stmt::Kind::While: {
                        while (loop_budget-- > 0 && (!st->expr || env.eval(st->expr.get()).as_bool())) {
                            for (const auto& c : st->body) self(self, c.get(), loop_budget);
                        }
                        break;
                    }
                    case Stmt::Kind::SysTask: {
                        if (emit_tasks && is_tran) {
                            if (st->task_name == "$display") {
                                next.pending_stdout += format_display(st->task_args, env);
                            } else if (st->task_name == "$stop") {
                                next.pending_stdout += "$stop\n";
                            } else if (st->task_name == "$error") {
                                next.pending_stderr += format_display(st->task_args, env);
                            } else if (st->task_name == "$fatal") {
                                next.fatal_message = format_display(st->task_args, env);
                            }
                        }
                        break;
                    }
                    default:
                        break;
                }
            };
            for (const auto& st : mod_->analogs) {
                int budget = 512;
                exec_analog(exec_analog, st.get(), budget);
            }
            if (!emit_tasks) {
                next.op_states = saved_ops;
            }
        };

        if (!mod_->internal_elec.empty()) {
            /* Relax internal electrical nodes (e.g. fn in vco_pwl.va, o1 in cmp_va.va) with scalar secant steps. */
            auto node_kcl = [&](std::size_t idx) -> double {
                const std::string nm = to_lower_str(mod_->internal_elec[idx]);
                double sum = 0.0;
                for (const auto& [key, val] : i_contribs) {
                    const std::size_t col = key.find(':');
                    if (key.substr(0u, col) == nm) sum += val;
                    if (key.substr(col + 1u) == nm) sum -= val;
                }
                return sum;
            };
            const auto base_vars = env.vars;
            for (int riter = 0; riter < 4; ++riter) {
                for (std::size_t ii = 0u; ii < mod_->internal_elec.size(); ++ii) {
                    const double v0 = next.internal_elec_v[ii];
                    env.vars = base_vars;
                    run_analog_pass(false);
                    const double f0 = node_kcl(ii);
                    if (std::abs(f0) < 1.0e-12) continue;
                    constexpr double dv = 1.0e-5;
                    next.internal_elec_v[ii] = v0 + dv;
                    env.vars = base_vars;
                    run_analog_pass(false);
                    const double f1 = node_kcl(ii);
                    const double g = (f1 - f0) / dv;
                    if (std::isfinite(g) && std::abs(g) > 1.0e-12) {
                        const double step = std::clamp(-f0 / g, -10.0, 10.0);
                        next.internal_elec_v[ii] = v0 + step;
                    } else {
                        next.internal_elec_v[ii] = v0;
                    }
                }
            }
            env.vars = base_vars;
        }
        run_analog_pass(true);

        next.vars = env.vars;
        if (is_tran) {
            if (initial_fire) next.initial_step_done = true;
            next.last_time = ctx.time_s;
        }
        trial_ = std::move(next);
        has_trial_ = true;

        /* Stamp voltage branches (both V(p,n) <+ expr and digital/wreal output bits). */
        for (std::size_t bi = 0u; bi < mod_->branches.size() && bi < branch_unks_.size(); ++bi) {
            const auto& bd = mod_->branches[bi];
            const UnknownId br = branch_unks_[bi];
            const double i_br = (br.value < ctx.x.size()) ? ctx.x[br.value] : 0.0;
            const double vp = (bd.port_p < port_v.size()) ? port_v[bd.port_p] : 0.0;
            const double vn = (bd.port_n.has_value() && *bd.port_n < port_v.size()) ? port_v[*bd.port_n] : 0.0;
            const double v_target = v_contribs.contains(bd.key) ? v_contribs.at(bd.key) : 0.0;

            if (bd.port_p < port_unks_.size() && port_unks_[bd.port_p].has_value()) {
                (void)target.add_f(*port_unks_[bd.port_p], i_br);
            }
            if (bd.port_n.has_value() && *bd.port_n < port_unks_.size() && port_unks_[*bd.port_n].has_value()) {
                (void)target.add_f(*port_unks_[*bd.port_n], -i_br);
            }
            (void)target.add_f(br, (vp - vn) - v_target);

            const auto& bs = br_slots_[bi];
            if (bs.p_br.has_value()) (void)target.add_df(*bs.p_br, 1.0);
            if (bs.n_br.has_value()) (void)target.add_df(*bs.n_br, -1.0);
            if (bs.br_p.has_value()) (void)target.add_df(*bs.br_p, 1.0);
            if (bs.br_n.has_value()) (void)target.add_df(*bs.br_n, -1.0);
        }

        /* Stamp current contributions I(p[,n]) <+ val directly into KCL on external ports. */
        for (const auto& [key, i_val] : i_contribs) {
            const std::size_t col = key.find(':');
            const std::string p_name = key.substr(0u, col);
            const std::string n_name = key.substr(col + 1u);
            auto find_port_unk = [&](const std::string& nm) -> std::optional<UnknownId> {
                if (nm.empty()) return std::nullopt;
                for (std::size_t pi = 0u; pi < mod_->flat_ports.size() && pi < port_unks_.size(); ++pi) {
                    if (to_lower_str(mod_->flat_ports[pi].base_name) == nm && mod_->flat_ports[pi].bit_index == -1) {
                        return port_unks_[pi];
                    }
                }
                return std::nullopt;
            };
            const auto pu = find_port_unk(p_name);
            const auto nu = find_port_unk(n_name);
            if (pu.has_value()) (void)target.add_f(*pu, i_val);
            if (nu.has_value()) (void)target.add_f(*nu, -i_val);
        }

        return Diagnostic::success();
    }

    void commit_trial() noexcept override {
        if (!has_trial_) return;
        if (!trial_.pending_stdout.empty()) {
            std::cout << trial_.pending_stdout;
            std::cout.flush();
        }
        if (!trial_.pending_stderr.empty()) {
            std::cerr << trial_.pending_stderr;
            std::cerr.flush();
        }
        committed_ = std::move(trial_);
        committed_.pending_stdout.clear();
        committed_.pending_stderr.clear();
        has_trial_ = false;
    }

    void rollback_trial() noexcept override {
        has_trial_ = false;
        trial_ = State{};
    }

    void reset_history() noexcept override {
        committed_ = State{};
        committed_.vars = init_vars_;
        committed_.cross_states.assign(mod_->cross_sites.size(), CrossState{});
        committed_.internal_elec_v.assign(mod_->internal_elec.size(), 0.0);
        committed_.op_states.assign(mod_->analog_op_count, AnalogOpState{});
        committed_.absdelta_last.assign(mod_->absdelta_count, 0.0);
        committed_.absdelta_init.assign(mod_->absdelta_count, false);
        committed_.prev_port_bits.clear();
        committed_.pending_nbas.clear();
        committed_.last_time = -1.0;
        committed_.initial_step_done = false;
        has_trial_ = false;
        trial_ = State{};
    }

private:
    struct BranchSlots {
        std::optional<core::SlotId> p_br;
        std::optional<core::SlotId> n_br;
        std::optional<core::SlotId> br_p;
        std::optional<core::SlotId> br_n;
    };

    struct PendingNba {
        std::string target;
        Val value;
        double due_time_s{0.0};
    };

    struct State {
        std::unordered_map<std::string, Val> vars;
        std::vector<CrossState> cross_states;
        std::vector<double> internal_elec_v;
        std::vector<AnalogOpState> op_states;
        std::vector<double> absdelta_last;
        std::vector<bool> absdelta_init;
        std::unordered_map<std::string, bool> prev_port_bits;
        std::vector<PendingNba> pending_nbas;
        double last_time{-1.0};
        bool initial_step_done{false};
        std::string pending_stdout;
        std::string pending_stderr;
        std::string fatal_message;
    };

    static void assign_var_in_env(EvalEnv& env, const std::string& low, const Val& rhs) {
        if (auto it = env.vars.find(low); it != env.vars.end()) {
            if (it->second.is_real) {
                it->second.rval = rhs.as_double();
                it->second.uval = static_cast<std::uint64_t>(std::max(0.0, it->second.rval));
            } else {
                it->second.uval = mask_width(
                    rhs.is_real ? static_cast<std::uint64_t>(std::max(0.0, rhs.rval)) : rhs.uval,
                    it->second.width);
                it->second.rval = static_cast<double>(it->second.uval);
            }
        } else {
            env.vars[low] = rhs;
        }
    }

    std::size_t snapshot_index_at(double t) const noexcept {
        if (timeline_.empty()) return 0u;
        const double key = t + 1.0e-18;
        const auto it = std::upper_bound(
            timeline_.begin(), timeline_.end(), key,
            [](double tv, const DigitalSnapshot& sn) { return tv < sn.time_s; });
        if (it == timeline_.begin()) return 0u;
        return static_cast<std::size_t>(std::distance(timeline_.begin(), it) - 1);
    }

    const DigitalSnapshot& snapshot_at(double t) const noexcept {
        if (timeline_.empty()) {
            static const DigitalSnapshot kEmpty{};
            return kEmpty;
        }
        return timeline_[snapshot_index_at(t)];
    }

    DeviceDescriptor desc_;
    std::shared_ptr<const VamsModuleDef> mod_;
    core::VamsInstanceSpec spec_;
    std::vector<std::optional<UnknownId>> port_unks_;
    std::vector<UnknownId> branch_unks_;
    std::vector<BranchSlots> br_slots_;
    std::unordered_map<std::string, Val> init_vars_;
    std::unordered_map<std::string, std::string> str_params_;
    std::vector<DigitalSnapshot> timeline_;
    State committed_{};
    State trial_{};
    bool has_trial_{false};
};

}  // namespace

/* ==================== Public Entry Points ==================== */

Diagnostic discover_vams_modules(
    const std::string& file_path,
    std::vector<std::string>& out_module_names) {
    out_module_names.clear();
    std::string text;
    double time_unit_s = 1.0;
    if (auto d = preprocess_vams_file(file_path, text, time_unit_s); !d.ok()) return d;
    std::vector<Token> toks;
    if (auto d = tokenize_vams(text, toks); !d.ok()) return d;
    for (std::size_t i = 0u; i + 1u < toks.size(); ++i) {
        if (toks[i].kind == TokKind::Ident && to_lower_str(toks[i].text) == "module" &&
            toks[i + 1u].kind == TokKind::Ident) {
            out_module_names.push_back(toks[i + 1u].text);
        }
    }
    if (out_module_names.empty()) {
        return Diagnostic::error(StatusCode::InvalidArgument, "no module declaration found in VAMS file '" + file_path + "'");
    }
    return Diagnostic::success();
}

std::size_t vams_device_branch_count(const core::VamsInstanceSpec& spec) {
    std::shared_ptr<const VamsModuleDef> mod;
    if (!load_vams_module(spec.file_path, spec.module_name, mod).ok()) return 0u;
    return mod->branches.size();
}

void collect_vams_breakpoints(
    const core::VamsInstanceSpec& spec,
    double t_start,
    double t_stop,
    std::vector<double>& out_breakpoints) {
    std::shared_ptr<const VamsModuleDef> mod;
    if (!load_vams_module(spec.file_path, spec.module_name, mod).ok()) return;
    const double delta = std::min(1.0e-15, 1.0e-4 * std::max(1.0e-12, t_stop - t_start));
    auto emit_pair = [&](double t_ev) {
        if (t_ev > t_start && t_ev <= t_stop) {
            if (t_ev - delta > t_start) out_breakpoints.push_back(t_ev - delta);
            out_breakpoints.push_back(t_ev);
        }
    };

    std::unordered_map<std::string, std::string> str_params;
    const auto init_vars = build_initial_vars(*mod, spec, str_params);
    const auto timeline = presimulate_initials(*mod, init_vars, str_params);
    for (const auto& sn : timeline) {
        if (sn.time_s > 0.0) emit_pair(sn.time_s);
    }

    for (const auto& td : mod->timer_sites) {
        if (td.period_s <= 0.0) {
            emit_pair(td.start_s);
        } else {
            double t_ev = td.start_s;
            for (std::size_t k = 0u; k < 10000u && t_ev <= t_stop; ++k) {
                emit_pair(t_ev);
                t_ev += td.period_s;
            }
        }
    }
}

Diagnostic create_vams_device(
    const core::VamsInstanceSpec& spec,
    std::span<const std::optional<UnknownId>> port_unks,
    std::span<const UnknownId> branch_unks,
    std::vector<std::pair<std::uint32_t, std::uint32_t>>& out_coords,
    std::unique_ptr<Device>& out_dev) {
    std::shared_ptr<const VamsModuleDef> mod;
    if (auto d = load_vams_module(spec.file_path, spec.module_name, mod); !d.ok()) return d;
    if (port_unks.size() != mod->flat_ports.size()) {
        return Diagnostic::error(
            StatusCode::InvalidArgument,
            "VAMS module '" + mod->name + "' expects " + std::to_string(mod->flat_ports.size()) +
                " ports, got " + std::to_string(port_unks.size()),
            spec.id);
    }
    if (branch_unks.size() != mod->branches.size()) {
        return Diagnostic::error(
            StatusCode::InvalidArgument,
            "VAMS module '" + mod->name + "' branch count mismatch",
            spec.id);
    }
    VamsDevice::record_stencil(*mod, port_unks, branch_unks, out_coords);
    std::vector<std::optional<UnknownId>> ports_vec(port_unks.begin(), port_unks.end());
    std::vector<UnknownId> br_vec(branch_unks.begin(), branch_unks.end());
    out_dev = std::make_unique<VamsDevice>(std::move(mod), spec, std::move(ports_vec), std::move(br_vec));
    return Diagnostic::success();
}

}  // namespace spice::devices
