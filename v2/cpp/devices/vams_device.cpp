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
#include <queue>
#include <sstream>
#include <string_view>
#include <type_traits>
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
            if (t3 == "<<=" || t3 == ">>=") {
                out_tokens.push_back(Token{TokKind::Op, t3, 0.0, 0u, 0u, false, false});
                i += 3u;
                continue;
            }
        }
        if (i + 1u < n) {
            const std::string t2 = src.substr(i, 2u);
            if (t2 == "<+" || t2 == "<=" || t2 == ">=" || t2 == "==" || t2 == "!=" ||
                t2 == "<<" || t2 == ">>" || t2 == "&&" || t2 == "||" ||
                t2 == "+=" || t2 == "-=" || t2 == "*=" || t2 == "/=" ||
                t2 == "&=" || t2 == "|=" || t2 == "^=" || t2 == "++" || t2 == "--" || t2 == "::") {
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
    enum class UnOp : std::uint8_t { None, Plus, Minus, LogNot, BitNot };
    enum class BinOp : std::uint8_t {
        None, Add, Sub, Mul, Div, Mod,
        Eq, Ne, Lt, Le, Gt, Ge,
        LogAnd, LogOr,
        BitAnd, BitOr, BitXor,
        Shl, Shr
    };
    enum class FnId : std::uint8_t {
        Unknown,
        Temp, Vt, ZeroNoise,
        Abs, Sqrt, Exp, LimExp, Ln, Log10,
        Sin, Cos, Tan, Asin, Acos, Atan, Atan2,
        Sinh, Cosh, Tanh, Pow, Min, Max, Floor, Ceil, Hypot,
        Rtoi, Itor,
        Transition, Slew, Ddt, Idt, IdtMod, LaplaceNd, LaplaceNp
    };
    Kind kind{Kind::Num};
    UnOp un_op{UnOp::None};
    BinOp bin_op{BinOp::None};
    FnId fn_id{FnId::Unknown};
    std::string text;
    std::string text2;
    double rval{0.0};
    std::uint64_t uval{0u};
    std::uint32_t width{32u};
    bool is_real{false};
    bool is_highz{false};
    bool is_param_str{false};
    bool is_array_var{false};
    std::int32_t var_id{-1};
    std::int32_t port_group_id{-1};
    std::int32_t v_p_elec{-1};
    std::int32_t v_n_elec{-1};
    int dir{0};
    int call_site_id{-1};
    std::vector<std::unique_ptr<Expr>> args;
};

struct EventAtom {
    enum class Kind { InitialStep, Timer, Cross, AbsDelta, SignalEdge, VarChange };
    Kind kind{Kind::InitialStep};
    std::string name;
    std::string name_low;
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
    std::string lhs_low;
    std::string lhs2_low;
    std::int32_t lhs_var_id{-1};
    std::int32_t contrib_i_p{-1};
    std::int32_t contrib_i_n{-1};
    int contrib_branch_id{-1};
    std::vector<std::string> lhs_concat;
    std::vector<std::string> lhs_concat_low;
    std::vector<std::int32_t> lhs_concat_var_ids;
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
    std::string lhs_low;
    std::int32_t lhs_var_id{-1};
    std::int32_t lhs_port_group_id{-1};
    std::vector<std::string> lhs_concat;
    std::vector<std::string> lhs_concat_low;
    std::vector<std::int32_t> lhs_concat_var_ids;
    std::vector<std::int32_t> lhs_concat_port_group_ids;
    std::unique_ptr<Expr> rhs;
};

struct FlatGate {
    enum class Op : std::uint8_t { And, Nand, Or, Nor, Xor, Xnor, Not, Buf };
    Op op{Op::Buf};
    std::uint32_t out_net{0u};
    std::uint32_t in_off{0u};
    std::uint32_t in_cnt{0u};
};

struct FlatCombNetlist {
    bool enabled{false};
    std::size_t net_count{0u};
    std::vector<std::pair<std::size_t, std::uint32_t>> in_port_nets;   /* (flat_port_idx, net_id) */
    std::vector<std::pair<std::uint32_t, std::uint32_t>> out_branch_nets; /* (branch_idx, net_id) */
    std::vector<std::uint32_t> gate_in_nets;
    std::vector<FlatGate> gates;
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
    struct PortBitGroup {
        std::uint32_t width{1u};
        std::vector<std::size_t> flat_indices;
    };
    std::string name;
    std::string file_path;
    double time_unit_s{1.0};
    std::vector<PortDecl> ports;
    std::vector<FlatPortBit> flat_ports;
    std::vector<PortBitGroup> port_groups;
    std::unordered_map<std::string, std::int32_t> port_group_by_name;
    std::vector<std::string> internal_elec;
    std::unordered_map<std::string, std::int32_t> elec_idx_by_name;
    std::unordered_set<std::string> real_nettypes;
    std::unordered_set<std::string> i_contrib_nodes;
    std::unordered_set<std::string> v_read_nodes;
    std::unordered_map<std::string, VarDecl> vars;
    std::vector<std::string> var_order;
    std::unordered_map<std::string, std::int32_t> var_id_by_name;
    std::vector<std::uint8_t> var_is_array;
    std::vector<std::uint8_t> var_is_param_str;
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
    bool uses_abstime{false};
    bool has_absdelta_always{false};
    bool has_analog_systasks{false};
    bool has_analog_absdelta{false};
    FlatCombNetlist flat_comb{};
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
        pkg_real_nettypes_.clear();
        while (!at_eof()) {
            if (cur().kind == TokKind::Ident && to_lower_str(cur().text) == "package") {
                advance();
                if (cur().kind == TokKind::Ident) {
                    const std::string pname = to_lower_str(advance().text);
                    eat(";");
                    while (!at_eof() && !(cur().kind == TokKind::Ident && to_lower_str(cur().text) == "endpackage")) {
                        if (cur().kind == TokKind::Ident && to_lower_str(cur().text) == "nettype") {
                            advance();
                            const bool is_real = (cur().kind == TokKind::Ident && to_lower_str(cur().text) == "real");
                            if (is_real) advance();
                            if (cur().kind == TokKind::Ident) {
                                const std::string alias = to_lower_str(advance().text);
                                if (is_real) pkg_real_nettypes_[pname].push_back(alias);
                            }
                            while (!at_eof() && cur().text != ";") advance();
                            eat(";");
                            continue;
                        }
                        advance();
                    }
                    if (!at_eof()) advance();
                    eat(";");
                }
                continue;
            }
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
                    eat(";");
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
    std::unordered_map<std::string, std::vector<std::string>> pkg_real_nettypes_;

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

    static double eval_const_expr(const Expr* e, const VamsModuleDef* mod, int depth = 0) {
        if (!e || depth > 16) return 0.0;
        switch (e->kind) {
            case Expr::Kind::Num:
                return e->rval;
            case Expr::Kind::Sized:
                return e->is_real ? e->rval : static_cast<double>(e->uval);
            case Expr::Kind::Ident: {
                if (mod) {
                    const auto it = mod->vars.find(to_lower_str(e->text));
                    if (it != mod->vars.end() && it->second.init_expr) {
                        return eval_const_expr(it->second.init_expr.get(), mod, depth + 1);
                    }
                }
                return 0.0;
            }
            case Expr::Kind::Unary: {
                const double a = !e->args.empty() ? eval_const_expr(e->args[0].get(), mod, depth + 1) : 0.0;
                if (e->text == "-") return -a;
                if (e->text == "+") return a;
                if (e->text == "!") return (a == 0.0) ? 1.0 : 0.0;
                if (e->text == "~") return static_cast<double>(~static_cast<std::int64_t>(std::llround(a)));
                return a;
            }
            case Expr::Kind::Binary: {
                const double a = e->args.size() > 0u ? eval_const_expr(e->args[0].get(), mod, depth + 1) : 0.0;
                const double b = e->args.size() > 1u ? eval_const_expr(e->args[1].get(), mod, depth + 1) : 0.0;
                if (e->text == "+") return a + b;
                if (e->text == "-") return a - b;
                if (e->text == "*") return a * b;
                if (e->text == "/") return (std::abs(b) > 1.0e-30) ? (a / b) : 0.0;
                if (e->text == "%") {
                    const auto ib = static_cast<std::int64_t>(std::llround(b));
                    return (ib != 0) ? static_cast<double>(static_cast<std::int64_t>(std::llround(a)) % ib) : 0.0;
                }
                if (e->text == "<<") return static_cast<double>(static_cast<std::int64_t>(std::llround(a)) << static_cast<int>(std::llround(b)));
                if (e->text == ">>") return static_cast<double>(static_cast<std::int64_t>(std::llround(a)) >> static_cast<int>(std::llround(b)));
                return 0.0;
            }
            default:
                return e->rval;
        }
    }

    bool parse_range(int& out_msb, int& out_lsb) {
        if (!eat("[")) return false;
        std::unique_ptr<Expr> e1, e2;
        if (!parse_expr(e1).ok()) return false;
        if (!eat(":")) return false;
        if (!parse_expr(e2).ok()) return false;
        if (!eat("]")) return false;
        out_msb = static_cast<int>(std::llround(eval_const_expr(e1.get(), cur_mod_)));
        out_lsb = static_cast<int>(std::llround(eval_const_expr(e2.get(), cur_mod_)));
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
                if (kw == "import") {
                    advance();
                    if (cur().kind == TokKind::Ident) {
                        const std::string pname = to_lower_str(advance().text);
                        if (eat("::")) {
                            if (eat("*")) {
                                if (const auto pit = pkg_real_nettypes_.find(pname); pit != pkg_real_nettypes_.end()) {
                                    for (const auto& al : pit->second) mod.real_nettypes.insert(al);
                                }
                            } else if (cur().kind == TokKind::Ident) {
                                const std::string sym = to_lower_str(advance().text);
                                if (const auto pit = pkg_real_nettypes_.find(pname); pit != pkg_real_nettypes_.end()) {
                                    if (std::find(pit->second.begin(), pit->second.end(), sym) != pit->second.end()) {
                                        mod.real_nettypes.insert(sym);
                                    }
                                }
                            }
                        }
                    }
                    while (!at_eof() && cur().text != ";") advance();
                    if (auto d = expect(";"); !d.ok()) return d;
                    continue;
                }
                const bool is_real_nettype_kw = mod.real_nettypes.contains(kw);
                if (kw == "input" || kw == "output" || kw == "inout" || kw == "electrical" ||
                    kw == "wreal" || is_real_nettype_kw) {
                    advance();
                    bool qual_reg = false;
                    bool qual_wire = false;
                    bool qual_elec = (kw == "electrical");
                    bool qual_wreal = (kw == "wreal" || is_real_nettype_kw);
                    if (kw == "input" || kw == "output" || kw == "inout") {
                        while (cur().kind == TokKind::Ident) {
                            const std::string qk = to_lower_str(cur().text);
                            if (qk == "reg") { qual_reg = true; advance(); }
                            else if (qk == "wire" || qk == "logic") { qual_wire = true; advance(); }
                            else if (qk == "electrical") { qual_elec = true; advance(); }
                            else if (qk == "wreal" || mod.real_nettypes.contains(qk)) { qual_elec = true; qual_wreal = true; advance(); }
                            else break;
                        }
                    }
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
                        if (qual_elec && !qual_wreal && has_header_list && !header_ports.contains(dlow)) {
                            if (std::find(mod.internal_elec.begin(), mod.internal_elec.end(), dname) == mod.internal_elec.end()) {
                                mod.internal_elec.push_back(dname);
                            }
                        } else if (qual_wreal && has_header_list && !header_ports.contains(dlow)) {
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
                            if (qual_elec) pd.is_electrical = true;
                            if (qual_wreal) { pd.is_electrical = true; pd.is_wreal = true; }
                            if (is_vec) { pd.is_vector = true; pd.msb = msb; pd.lsb = lsb; }
                            if (qual_reg || qual_wire) {
                                VarDecl vd{};
                                vd.name = dname;
                                vd.type = qual_reg ? VarDecl::Type::Reg : VarDecl::Type::Wire;
                                vd.width = is_vec ? static_cast<std::uint32_t>(std::abs(msb - lsb) + 1) : 1u;
                                if (!mod.vars.contains(dlow)) mod.var_order.push_back(dlow);
                                mod.vars[dlow] = std::move(vd);
                            }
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
                    AssignStmt as{};
                    if (eat("{")) {
                        while (!at_eof() && cur().text != "}") {
                            if (cur().kind != TokKind::Ident) {
                                return Diagnostic::error(StatusCode::InvalidArgument, "expected identifier in VAMS assign concat");
                            }
                            as.lhs_concat.push_back(advance().text);
                            if (!eat(",")) break;
                        }
                        if (auto d = expect("}"); !d.ok()) return d;
                        if (!as.lhs_concat.empty()) as.lhs = as.lhs_concat.front();
                    } else {
                        if (cur().kind != TokKind::Ident) {
                            return Diagnostic::error(StatusCode::InvalidArgument, "expected lhs in VAMS assign");
                        }
                        as.lhs = advance().text;
                    }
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
        eat(";");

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
            if (st) collect_analog_branches(mod, *st);
        }
        auto scan_expr_abstime = [&](auto&& self, const Expr* e) -> void {
            if (!e) return;
            if (e->kind == Expr::Kind::AbsTime) mod.uses_abstime = true;
            for (const auto& a : e->args) self(self, a.get());
        };
        auto scan_stmt_flags = [&](auto&& self, const Stmt* st) -> void {
            if (!st) return;
            scan_expr_abstime(scan_expr_abstime, st->expr.get());
            scan_expr_abstime(scan_expr_abstime, st->delay_expr.get());
            scan_expr_abstime(scan_expr_abstime, st->lhs_bit_expr.get());
            for (const auto& ev : st->events) {
                if (ev.kind == EventAtom::Kind::AbsDelta) mod.has_absdelta_always = true;
                scan_expr_abstime(scan_expr_abstime, ev.arg0.get());
                scan_expr_abstime(scan_expr_abstime, ev.arg1.get());
                scan_expr_abstime(scan_expr_abstime, ev.arg2.get());
            }
            for (const auto& ta : st->task_args) scan_expr_abstime(scan_expr_abstime, ta.get());
            self(self, st->for_init.get());
            self(self, st->for_step.get());
            for (const auto& c : st->body) self(self, c.get());
            for (const auto& c : st->else_body) self(self, c.get());
            for (const auto& ci : st->case_items) {
                for (const auto& le : ci.first) scan_expr_abstime(scan_expr_abstime, le.get());
                self(self, ci.second.get());
            }
            self(self, st->default_stmt.get());
        };
        for (const auto& as : mod.assigns) scan_expr_abstime(scan_expr_abstime, as.rhs.get());
        for (const auto& ab : mod.always_blocks) scan_stmt_flags(scan_stmt_flags, ab.get());
        build_flat_comb(mod);
        resolve_ast(mod);
        return Diagnostic::success();
    }

    static Expr::UnOp map_un_op(const std::string& s) noexcept {
        if (s == "+") return Expr::UnOp::Plus;
        if (s == "-") return Expr::UnOp::Minus;
        if (s == "!") return Expr::UnOp::LogNot;
        if (s == "~") return Expr::UnOp::BitNot;
        return Expr::UnOp::None;
    }

    static Expr::BinOp map_bin_op(const std::string& s) noexcept {
        if (s == "+") return Expr::BinOp::Add;
        if (s == "-") return Expr::BinOp::Sub;
        if (s == "*") return Expr::BinOp::Mul;
        if (s == "/") return Expr::BinOp::Div;
        if (s == "%") return Expr::BinOp::Mod;
        if (s == "==") return Expr::BinOp::Eq;
        if (s == "!=") return Expr::BinOp::Ne;
        if (s == "<") return Expr::BinOp::Lt;
        if (s == "<=") return Expr::BinOp::Le;
        if (s == ">") return Expr::BinOp::Gt;
        if (s == ">=") return Expr::BinOp::Ge;
        if (s == "&&") return Expr::BinOp::LogAnd;
        if (s == "||") return Expr::BinOp::LogOr;
        if (s == "&") return Expr::BinOp::BitAnd;
        if (s == "|") return Expr::BinOp::BitOr;
        if (s == "^") return Expr::BinOp::BitXor;
        if (s == "<<") return Expr::BinOp::Shl;
        if (s == ">>") return Expr::BinOp::Shr;
        return Expr::BinOp::None;
    }

    static Expr::FnId map_fn_id(const std::string& fn) noexcept {
        if (fn == "$temperature") return Expr::FnId::Temp;
        if (fn == "$vt") return Expr::FnId::Vt;
        if (fn == "white_noise" || fn == "flicker_noise" || fn == "$bound_step") return Expr::FnId::ZeroNoise;
        if (fn == "abs") return Expr::FnId::Abs;
        if (fn == "sqrt") return Expr::FnId::Sqrt;
        if (fn == "exp") return Expr::FnId::Exp;
        if (fn == "limexp") return Expr::FnId::LimExp;
        if (fn == "ln") return Expr::FnId::Ln;
        if (fn == "log") return Expr::FnId::Log10;
        if (fn == "sin" || fn == "$sin") return Expr::FnId::Sin;
        if (fn == "cos" || fn == "$cos") return Expr::FnId::Cos;
        if (fn == "tan") return Expr::FnId::Tan;
        if (fn == "asin") return Expr::FnId::Asin;
        if (fn == "acos") return Expr::FnId::Acos;
        if (fn == "atan") return Expr::FnId::Atan;
        if (fn == "atan2") return Expr::FnId::Atan2;
        if (fn == "sinh") return Expr::FnId::Sinh;
        if (fn == "cosh") return Expr::FnId::Cosh;
        if (fn == "tanh") return Expr::FnId::Tanh;
        if (fn == "pow") return Expr::FnId::Pow;
        if (fn == "min") return Expr::FnId::Min;
        if (fn == "max") return Expr::FnId::Max;
        if (fn == "floor") return Expr::FnId::Floor;
        if (fn == "ceil") return Expr::FnId::Ceil;
        if (fn == "hypot") return Expr::FnId::Hypot;
        if (fn == "$rtoi") return Expr::FnId::Rtoi;
        if (fn == "$itor") return Expr::FnId::Itor;
        if (fn == "transition") return Expr::FnId::Transition;
        if (fn == "slew") return Expr::FnId::Slew;
        if (fn == "ddt") return Expr::FnId::Ddt;
        if (fn == "idt") return Expr::FnId::Idt;
        if (fn == "idtmod") return Expr::FnId::IdtMod;
        if (fn == "laplace_nd") return Expr::FnId::LaplaceNd;
        if (fn == "laplace_np") return Expr::FnId::LaplaceNp;
        return Expr::FnId::Unknown;
    }

    static void resolve_ast(VamsModuleDef& mod) {
        mod.var_id_by_name.clear();
        mod.var_is_array.assign(mod.var_order.size(), 0u);
        mod.var_is_param_str.assign(mod.var_order.size(), 0u);
        for (std::size_t i = 0u; i < mod.var_order.size(); ++i) {
            const auto& key = mod.var_order[i];
            mod.var_id_by_name[key] = static_cast<std::int32_t>(i);
            if (const auto vit = mod.vars.find(key); vit != mod.vars.end()) {
                mod.var_is_array[i] = vit->second.is_array ? 1u : 0u;
                mod.var_is_param_str[i] = (vit->second.type == VarDecl::Type::ParamStr) ? 1u : 0u;
            }
        }

        mod.port_groups.clear();
        mod.port_group_by_name.clear();
        for (const auto& pd : mod.ports) {
            const std::string low = to_lower_str(pd.name);
            VamsModuleDef::PortBitGroup pg{};
            pg.width = pd.is_vector ? static_cast<std::uint32_t>(std::abs(pd.msb - pd.lsb) + 1) : 1u;
            const std::int32_t id = static_cast<std::int32_t>(mod.port_groups.size());
            mod.port_group_by_name[low] = id;
            mod.port_groups.push_back(std::move(pg));
        }
        mod.elec_idx_by_name.clear();
        for (const auto& fb : mod.flat_ports) {
            const std::string low = to_lower_str(fb.base_name);
            if (const auto pit = mod.port_group_by_name.find(low); pit != mod.port_group_by_name.end()) {
                mod.port_groups[static_cast<std::size_t>(pit->second)].flat_indices.push_back(fb.flat_idx);
            }
            if (fb.bit_index == -1) {
                mod.elec_idx_by_name[low] = static_cast<std::int32_t>(fb.flat_idx);
            }
        }
        for (std::size_t ii = 0u; ii < mod.internal_elec.size(); ++ii) {
            const std::string low = to_lower_str(mod.internal_elec[ii]);
            mod.elec_idx_by_name[low] = static_cast<std::int32_t>(mod.flat_ports.size() + ii);
        }

        auto lookup_var = [&](const std::string& low) -> std::int32_t {
            if (const auto it = mod.var_id_by_name.find(low); it != mod.var_id_by_name.end()) return it->second;
            return -1;
        };
        auto lookup_pg = [&](const std::string& low) -> std::int32_t {
            if (const auto it = mod.port_group_by_name.find(low); it != mod.port_group_by_name.end()) return it->second;
            return -1;
        };
        auto lookup_elec = [&](const std::string& low) -> std::int32_t {
            if (low.empty()) return -1;
            if (const auto it = mod.elec_idx_by_name.find(low); it != mod.elec_idx_by_name.end()) return it->second;
            return -1;
        };

        auto res_expr = [&](auto&& self, Expr* e) -> void {
            if (!e) return;
            switch (e->kind) {
                case Expr::Kind::Ident:
                case Expr::Kind::BitSelect:
                case Expr::Kind::PartSelect: {
                    const std::string low = to_lower_str(e->text);
                    e->var_id = lookup_var(low);
                    e->port_group_id = lookup_pg(low);
                    if (e->var_id >= 0) {
                        const auto vi = static_cast<std::size_t>(e->var_id);
                        e->is_array_var = (mod.var_is_array[vi] != 0u);
                        e->is_param_str = (mod.var_is_param_str[vi] != 0u);
                    }
                    break;
                }
                case Expr::Kind::Unary:
                    e->un_op = map_un_op(e->text);
                    break;
                case Expr::Kind::Binary:
                    e->bin_op = map_bin_op(e->text);
                    break;
                case Expr::Kind::Voltage:
                    e->v_p_elec = lookup_elec(to_lower_str(e->text));
                    e->v_n_elec = lookup_elec(to_lower_str(e->text2));
                    break;
                case Expr::Kind::Call:
                    e->fn_id = map_fn_id(e->text);
                    break;
                default:
                    break;
            }
            for (const auto& a : e->args) self(self, a.get());
        };

        auto res_stmt = [&](auto&& self, Stmt* st) -> void {
            if (!st) return;
            st->lhs_low = to_lower_str(st->lhs);
            st->lhs2_low = to_lower_str(st->lhs2);
            st->lhs_var_id = lookup_var(st->lhs_low);
            if (st->kind == Stmt::Kind::ContribI) {
                st->contrib_i_p = lookup_elec(st->lhs_low);
                st->contrib_i_n = lookup_elec(st->lhs2_low);
            }
            st->lhs_concat_low.clear();
            st->lhs_concat_var_ids.clear();
            st->lhs_concat_low.reserve(st->lhs_concat.size());
            st->lhs_concat_var_ids.reserve(st->lhs_concat.size());
            for (const auto& nm : st->lhs_concat) {
                const std::string low = to_lower_str(nm);
                st->lhs_concat_var_ids.push_back(lookup_var(low));
                st->lhs_concat_low.push_back(low);
            }
            res_expr(res_expr, st->expr.get());
            res_expr(res_expr, st->delay_expr.get());
            res_expr(res_expr, st->lhs_bit_expr.get());
            for (auto& ev : st->events) {
                ev.name_low = to_lower_str(ev.name);
                res_expr(res_expr, ev.arg0.get());
                res_expr(res_expr, ev.arg1.get());
                res_expr(res_expr, ev.arg2.get());
            }
            for (const auto& ta : st->task_args) res_expr(res_expr, ta.get());
            self(self, st->for_init.get());
            self(self, st->for_step.get());
            for (const auto& c : st->body) self(self, c.get());
            for (const auto& c : st->else_body) self(self, c.get());
            for (const auto& ci : st->case_items) {
                for (const auto& le : ci.first) res_expr(res_expr, le.get());
                self(self, ci.second.get());
            }
            self(self, st->default_stmt.get());
        };

        for (auto& [_, vd] : mod.vars) res_expr(res_expr, vd.init_expr.get());
        for (auto& as : mod.assigns) {
            as.lhs_low = to_lower_str(as.lhs);
            as.lhs_var_id = lookup_var(as.lhs_low);
            as.lhs_port_group_id = lookup_pg(as.lhs_low);
            as.lhs_concat_low.clear();
            as.lhs_concat_var_ids.clear();
            as.lhs_concat_port_group_ids.clear();
            for (const auto& nm : as.lhs_concat) {
                const std::string low = to_lower_str(nm);
                as.lhs_concat_var_ids.push_back(lookup_var(low));
                as.lhs_concat_port_group_ids.push_back(lookup_pg(low));
                as.lhs_concat_low.push_back(low);
            }
            res_expr(res_expr, as.rhs.get());
        }
        for (const auto& st : mod.initials) res_stmt(res_stmt, st.get());
        for (const auto& st : mod.always_blocks) res_stmt(res_stmt, st.get());
        mod.has_analog_systasks = false;
        mod.has_analog_absdelta = false;
        auto scan_analog_flags = [&](auto&& self, const Stmt* st) -> void {
            if (!st) return;
            if (st->kind == Stmt::Kind::SysTask &&
                (st->task_name == "$display" || st->task_name == "$stop" ||
                 st->task_name == "$error" || st->task_name == "$fatal")) {
                mod.has_analog_systasks = true;
            }
            for (const auto& ev : st->events) {
                if (ev.kind == EventAtom::Kind::AbsDelta) mod.has_analog_absdelta = true;
            }
            self(self, st->for_init.get());
            self(self, st->for_step.get());
            for (const auto& c : st->body) self(self, c.get());
            for (const auto& c : st->else_body) self(self, c.get());
            for (const auto& ci : st->case_items) self(self, ci.second.get());
            self(self, st->default_stmt.get());
        };
        for (const auto& st : mod.analogs) {
            res_stmt(res_stmt, st.get());
            scan_analog_flags(scan_analog_flags, st.get());
        }
        for (const auto& cs : mod.cross_sites) res_expr(res_expr, cs.expr.get());
        for (const auto& ts : mod.timer_sites) {
            res_expr(res_expr, ts.start_expr.get());
            res_expr(res_expr, ts.period_expr.get());
            res_expr(res_expr, ts.tol_expr.get());
        }
        for (auto& [_, td] : mod.tasks) res_stmt(res_stmt, td.body.get());
    }

    static void build_flat_comb(VamsModuleDef& mod) {
        if (!mod.analogs.empty() || !mod.always_blocks.empty() || !mod.initials.empty() || mod.assigns.empty()) {
            return;
        }
        for (const auto& fb : mod.flat_ports) {
            if (fb.bit_index != -1 || fb.is_wreal || fb.is_electrical) return;
        }
        FlatCombNetlist fc{};
        std::unordered_map<std::string, std::uint32_t> net_ids;
        auto intern_net = [&](const std::string& nm) -> std::uint32_t {
            const std::string low = to_lower_str(nm);
            const auto [it, ins] = net_ids.emplace(low, static_cast<std::uint32_t>(net_ids.size()));
            return it->second;
        };
        auto flatten_chain = [](const Expr* e, const std::string& op, std::vector<std::string>& out) -> bool {
            if (!e) return false;
            if (e->kind == Expr::Kind::Ident) {
                out.push_back(e->text);
                return true;
            }
            if (e->kind == Expr::Kind::Binary && e->text == op && e->args.size() == 2u) {
                auto rec = [&](auto&& self, const Expr* n) -> bool {
                    if (!n) return false;
                    if (n->kind == Expr::Kind::Ident) { out.push_back(n->text); return true; }
                    if (n->kind == Expr::Kind::Binary && n->text == op && n->args.size() == 2u) {
                        return self(self, n->args[0].get()) && self(self, n->args[1].get());
                    }
                    return false;
                };
                return rec(rec, e);
            }
            return false;
        };

        std::vector<FlatGate> raw_gates;
        std::vector<std::uint32_t> raw_in_nets;
        raw_gates.reserve(mod.assigns.size());
        for (const auto& as : mod.assigns) {
            if (!as.lhs_concat.empty() || !as.rhs) return;
            FlatGate g{};
            g.out_net = intern_net(as.lhs);
            std::vector<std::string> ins;
            const Expr* r = as.rhs.get();
            if (r->kind == Expr::Kind::Ident) {
                g.op = FlatGate::Op::Buf;
                ins.push_back(r->text);
            } else if (r->kind == Expr::Kind::Unary && (r->text == "~" || r->text == "!") && r->args.size() == 1u) {
                const Expr* sub = r->args[0].get();
                if (sub->kind == Expr::Kind::Ident) {
                    g.op = FlatGate::Op::Not;
                    ins.push_back(sub->text);
                } else if (sub->kind == Expr::Kind::Binary &&
                           (sub->text == "&" || sub->text == "|" || sub->text == "^") &&
                           flatten_chain(sub, sub->text, ins)) {
                    g.op = (sub->text == "&") ? FlatGate::Op::Nand
                         : (sub->text == "|") ? FlatGate::Op::Nor
                                              : FlatGate::Op::Xnor;
                } else {
                    return;
                }
            } else if (r->kind == Expr::Kind::Binary &&
                       (r->text == "&" || r->text == "|" || r->text == "^") &&
                       flatten_chain(r, r->text, ins)) {
                g.op = (r->text == "&") ? FlatGate::Op::And
                     : (r->text == "|") ? FlatGate::Op::Or
                                          : FlatGate::Op::Xor;
            } else {
                return;
            }
            g.in_off = static_cast<std::uint32_t>(raw_in_nets.size());
            g.in_cnt = static_cast<std::uint32_t>(ins.size());
            for (const auto& inm : ins) raw_in_nets.push_back(intern_net(inm));
            raw_gates.push_back(g);
        }

        const std::size_t n_nets = net_ids.size();
        const std::size_t n_gates = raw_gates.size();
        /* Match assign evaluation order by letting each net's final assignment define topological dependency. */
        std::vector<std::uint32_t> driver_gate(n_nets, std::numeric_limits<std::uint32_t>::max());
        for (std::size_t gi = 0u; gi < n_gates; ++gi) {
            driver_gate[raw_gates[gi].out_net] = static_cast<std::uint32_t>(gi);
        }
        std::vector<std::vector<std::uint32_t>> fanout(n_nets);
        std::vector<std::uint32_t> in_deg(n_gates, 0u);
        for (std::size_t gi = 0u; gi < n_gates; ++gi) {
            const auto& g = raw_gates[gi];
            for (std::uint32_t k = 0u; k < g.in_cnt; ++k) {
                const std::uint32_t ni = raw_in_nets[g.in_off + k];
                const std::uint32_t dg = driver_gate[ni];
                if (dg != std::numeric_limits<std::uint32_t>::max() && dg != static_cast<std::uint32_t>(gi)) {
                    ++in_deg[gi];
                    fanout[ni].push_back(static_cast<std::uint32_t>(gi));
                }
            }
        }
        std::queue<std::uint32_t> q;
        for (std::size_t gi = 0u; gi < n_gates; ++gi) {
            if (in_deg[gi] == 0u) q.push(static_cast<std::uint32_t>(gi));
        }
        std::vector<std::uint8_t> placed(n_gates, 0u);
        fc.gates.reserve(n_gates);
        while (!q.empty()) {
            const std::uint32_t gi = q.front();
            q.pop();
            placed[gi] = 1u;
            fc.gates.push_back(raw_gates[gi]);
            for (std::uint32_t fg : fanout[raw_gates[gi].out_net]) {
                if (--in_deg[fg] == 0u) q.push(fg);
            }
        }
        for (std::size_t gi = 0u; gi < n_gates; ++gi) {
            if (placed[gi] == 0u) fc.gates.push_back(raw_gates[gi]);
        }

        for (const auto& fb : mod.flat_ports) {
            const auto it = net_ids.find(to_lower_str(fb.base_name));
            if (it == net_ids.end()) continue;
            if (!fb.is_output) {
                fc.in_port_nets.emplace_back(fb.flat_idx, it->second);
            } else {
                const std::string key = "dout:" + std::to_string(fb.flat_idx);
                if (const auto bit = mod.branch_by_key.find(key); bit != mod.branch_by_key.end()) {
                    fc.out_branch_nets.emplace_back(static_cast<std::uint32_t>(bit->second), it->second);
                }
            }
        }
        fc.gate_in_nets = std::move(raw_in_nets);
        fc.net_count = n_nets;
        fc.enabled = true;
        mod.flat_comb = std::move(fc);
    }

    std::optional<std::size_t> find_scalar_port(const VamsModuleDef& mod, const std::string& name) const {
        const std::string low = to_lower_str(name);
        for (const auto& fb : mod.flat_ports) {
            if (to_lower_str(fb.base_name) == low && fb.bit_index == -1) return fb.flat_idx;
        }
        return std::nullopt;
    }

    void collect_v_reads(VamsModuleDef& mod, const Expr* e) {
        if (!e) return;
        if (e->kind == Expr::Kind::Voltage) {
            if (!e->text.empty()) mod.v_read_nodes.insert(to_lower_str(e->text));
            if (!e->text2.empty()) mod.v_read_nodes.insert(to_lower_str(e->text2));
        }
        for (const auto& a : e->args) collect_v_reads(mod, a.get());
    }

    void collect_analog_branches(VamsModuleDef& mod, Stmt& st) {
        st.lhs_low = to_lower_str(st.lhs);
        st.lhs2_low = to_lower_str(st.lhs2);
        collect_v_reads(mod, st.expr.get());
        collect_v_reads(mod, st.delay_expr.get());
        collect_v_reads(mod, st.lhs_bit_expr.get());
        for (const auto& ev : st.events) {
            collect_v_reads(mod, ev.arg0.get());
            collect_v_reads(mod, ev.arg1.get());
            collect_v_reads(mod, ev.arg2.get());
        }
        for (const auto& ta : st.task_args) collect_v_reads(mod, ta.get());
        if (st.kind == Stmt::Kind::ContribV) {
            const auto p = find_scalar_port(mod, st.lhs);
            const std::optional<std::size_t> n = st.lhs2.empty() ? std::nullopt : find_scalar_port(mod, st.lhs2);
            if (p.has_value()) {
                const std::string key = "v:" + st.lhs_low + ":" + st.lhs2_low;
                if (!mod.branch_by_key.contains(key)) {
                    mod.branch_by_key[key] = mod.branches.size();
                    mod.branches.push_back(VamsModuleDef::BranchDef{*p, n, false, key});
                }
                st.contrib_branch_id = static_cast<int>(mod.branch_by_key.at(key));
            }
        } else if (st.kind == Stmt::Kind::ContribI) {
            if (!st.lhs_low.empty()) mod.i_contrib_nodes.insert(st.lhs_low);
            if (!st.lhs2_low.empty()) mod.i_contrib_nodes.insert(st.lhs2_low);
        }
        if (st.for_init) collect_analog_branches(mod, *st.for_init);
        if (st.for_step) collect_analog_branches(mod, *st.for_step);
        for (const auto& b : st.body) {
            if (b) collect_analog_branches(mod, *b);
        }
        for (const auto& b : st.else_body) {
            if (b) collect_analog_branches(mod, *b);
        }
        for (const auto& ci : st.case_items) {
            for (const auto& le : ci.first) collect_v_reads(mod, le.get());
            if (ci.second) collect_analog_branches(mod, *ci.second);
        }
        if (st.default_stmt) collect_analog_branches(mod, *st.default_stmt);
    }

    Diagnostic parse_assign_rhs_tail(std::unique_ptr<Stmt>& st, bool need_semi) {
        std::string compound_op;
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
                const bool wrapped = eat("(");
                if (cur().kind != TokKind::Ident) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "expected signal in NBA event control");
                }
                st->nba_event_sig = advance().text;
                if (wrapped) {
                    if (auto d = expect(")"); !d.ok()) return d;
                }
                st->has_event_nba = true;
                if (auto d = expect(")"); !d.ok()) return d;
            }
        } else if (cur().kind == TokKind::Op &&
                   (cur().text == "<<=" || cur().text == ">>=" || cur().text == "+=" || cur().text == "-=" ||
                    cur().text == "*=" || cur().text == "/=" || cur().text == "&=" || cur().text == "|=" ||
                    cur().text == "^=")) {
            const std::string op = advance().text;
            compound_op = op.substr(0u, op.size() - 1u);
            st->kind = Stmt::Kind::AssignBlocking;
        } else {
            return Diagnostic::error(StatusCode::InvalidArgument,
                                     "expected '=' or '<=' after '" + st->lhs + "', got '" + cur().text + "'");
        }
        if (auto d = parse_expr(st->expr); !d.ok()) return d;
        if (!compound_op.empty()) {
            auto lhs_e = std::make_unique<Expr>();
            if (st->lhs_bit_expr) {
                lhs_e->kind = Expr::Kind::BitSelect;
                lhs_e->text = st->lhs;
                lhs_e->args.push_back(clone_expr(st->lhs_bit_expr.get()));
            } else {
                lhs_e->kind = Expr::Kind::Ident;
                lhs_e->text = st->lhs;
            }
            auto bin = std::make_unique<Expr>();
            bin->kind = Expr::Kind::Binary;
            bin->text = compound_op;
            bin->args.push_back(std::move(lhs_e));
            bin->args.push_back(std::move(st->expr));
            st->expr = std::move(bin);
        }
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
                            const bool wrapped = eat("(");
                            if (cur().kind != TokKind::Ident) {
                                return Diagnostic::error(StatusCode::InvalidArgument, "expected signal after posedge/negedge");
                            }
                            ev.name = advance().text;
                            if (wrapped) {
                                if (auto d = expect(")"); !d.ok()) return d;
                            }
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
        if (cur().kind == TokKind::Op && (cur().text == "++" || cur().text == "--")) {
            const std::string op = (advance().text == "++") ? "+" : "-";
            if (cur().kind != TokKind::Ident) {
                return Diagnostic::error(StatusCode::InvalidArgument, "expected identifier after ++/--");
            }
            const std::string nm = advance().text;
            if (auto d = expect(";"); !d.ok()) return d;
            auto st = std::make_unique<Stmt>();
            st->kind = Stmt::Kind::AssignBlocking;
            st->lhs = nm;
            auto lhs_e = std::make_unique<Expr>();
            lhs_e->kind = Expr::Kind::Ident;
            lhs_e->text = nm;
            auto one_e = std::make_unique<Expr>();
            one_e->kind = Expr::Kind::Num;
            one_e->rval = 1.0;
            one_e->uval = 1u;
            auto bin = std::make_unique<Expr>();
            bin->kind = Expr::Kind::Binary;
            bin->text = op;
            bin->args.push_back(std::move(lhs_e));
            bin->args.push_back(std::move(one_e));
            st->expr = std::move(bin);
            out_st = std::move(st);
            return Diagnostic::success();
        }
        if (cur().kind == TokKind::Ident) {
            auto st = std::make_unique<Stmt>();
            st->lhs = advance().text;
            if (cur().kind == TokKind::Op && (cur().text == "++" || cur().text == "--")) {
                const std::string op = (advance().text == "++") ? "+" : "-";
                if (auto d = expect(";"); !d.ok()) return d;
                st->kind = Stmt::Kind::AssignBlocking;
                auto lhs_e = std::make_unique<Expr>();
                lhs_e->kind = Expr::Kind::Ident;
                lhs_e->text = st->lhs;
                auto one_e = std::make_unique<Expr>();
                one_e->kind = Expr::Kind::Num;
                one_e->rval = 1.0;
                one_e->uval = 1u;
                auto bin = std::make_unique<Expr>();
                bin->kind = Expr::Kind::Binary;
                bin->text = op;
                bin->args.push_back(std::move(lhs_e));
                bin->args.push_back(std::move(one_e));
                st->expr = std::move(bin);
                out_st = std::move(st);
                return Diagnostic::success();
            }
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
        c->un_op = e->un_op;
        c->bin_op = e->bin_op;
        c->fn_id = e->fn_id;
        c->text = e->text;
        c->text2 = e->text2;
        c->rval = e->rval;
        c->uval = e->uval;
        c->width = e->width;
        c->is_real = e->is_real;
        c->is_highz = e->is_highz;
        c->is_param_str = e->is_param_str;
        c->is_array_var = e->is_array_var;
        c->var_id = e->var_id;
        c->port_group_id = e->port_group_id;
        c->v_p_elec = e->v_p_elec;
        c->v_n_elec = e->v_n_elec;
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
                     e->text == "idt" || e->text == "idtmod" || e->text == "laplace_nd" || e->text == "laplace_np")) {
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
    std::string_view sval{};

    double as_double() const noexcept { return is_real ? rval : static_cast<double>(uval); }
    bool as_bool() const noexcept { return is_real ? (rval != 0.0) : (uval != 0u); }
};
static_assert(std::is_trivially_copyable_v<Val>);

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
    std::vector<Val> flat_vars;
    std::unordered_map<std::string, Val> extra_vars;
};

struct EvalEnv {
    const VamsModuleDef* mod{nullptr};
    std::vector<Val>* flat_vars{nullptr};
    std::unordered_map<std::string, Val>* extra_vars{nullptr};
    const std::unordered_map<std::string, std::string>* str_params{nullptr};
    std::span<const double> port_v;
    double vdd_volts{1.0};
    double abstime{0.0};
    double prev_time_s{0.0};
    bool is_tran{false};
    bool ac_ddt_mode{false};
    std::vector<CrossState>* cross_states{nullptr};
    std::vector<double>* internal_elec_v{nullptr};
    std::vector<AnalogOpState>* op_states{nullptr};

    std::uint32_t port_width_by_pg(std::int32_t pg_id) const noexcept {
        if (pg_id >= 0 && mod != nullptr && static_cast<std::size_t>(pg_id) < mod->port_groups.size()) {
            return mod->port_groups[static_cast<std::size_t>(pg_id)].width;
        }
        return 32u;
    }

    std::uint64_t read_port_bits_by_pg(std::int32_t pg_id) const noexcept {
        if (pg_id < 0 || mod == nullptr || static_cast<std::size_t>(pg_id) >= mod->port_groups.size()) {
            return 0u;
        }
        std::uint64_t val = 0u;
        const double thresh = 0.5 * vdd_volts;
        for (std::size_t flat_idx : mod->port_groups[static_cast<std::size_t>(pg_id)].flat_indices) {
            const bool high = (flat_idx < port_v.size()) && (port_v[flat_idx] >= thresh);
            val = (val << 1u) | (high ? std::uint64_t{1} : std::uint64_t{0});
        }
        return val;
    }

    const Val* find_var_ptr(const Expr* e) const noexcept {
        if (e->var_id >= 0 && flat_vars != nullptr && static_cast<std::size_t>(e->var_id) < flat_vars->size()) {
            return &(*flat_vars)[static_cast<std::size_t>(e->var_id)];
        }
        if (extra_vars != nullptr && !extra_vars->empty()) {
            if (auto it = extra_vars->find(to_lower_str(e->text)); it != extra_vars->end()) {
                return &it->second;
            }
        }
        return nullptr;
    }

    std::uint32_t self_width(const Expr* e) const noexcept {
        if (!e) return 32u;
        switch (e->kind) {
            case Expr::Kind::Num: return 32u;
            case Expr::Kind::Sized: return e->width;
            case Expr::Kind::Str: return 0u;
            case Expr::Kind::Ident: {
                if (const Val* vp = find_var_ptr(e); vp != nullptr) return vp->width;
                return port_width_by_pg(e->port_group_id);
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
                return (e->un_op == Expr::UnOp::LogNot) ? 1u : (e->args.empty() ? 32u : self_width(e->args[0].get()));
            case Expr::Kind::Binary: {
                switch (e->bin_op) {
                    case Expr::BinOp::Eq:
                    case Expr::BinOp::Ne:
                    case Expr::BinOp::Lt:
                    case Expr::BinOp::Le:
                    case Expr::BinOp::Gt:
                    case Expr::BinOp::Ge:
                    case Expr::BinOp::LogAnd:
                    case Expr::BinOp::LogOr:
                        return 1u;
                    case Expr::BinOp::Shl:
                    case Expr::BinOp::Shr:
                        return e->args.size() >= 1u ? self_width(e->args[0].get()) : 32u;
                    default: {
                        const std::uint32_t lw = e->args.size() >= 1u ? self_width(e->args[0].get()) : 32u;
                        const std::uint32_t rw = e->args.size() >= 2u ? self_width(e->args[1].get()) : 32u;
                        return std::max(lw, rw);
                    }
                }
            }
            case Expr::Kind::Ternary:
                return (e->args.size() >= 3u)
                           ? std::max(self_width(e->args[1].get()), self_width(e->args[2].get()))
                           : 32u;
            case Expr::Kind::Voltage:
            case Expr::Kind::AbsTime:
            case Expr::Kind::LastCrossing:
            case Expr::Kind::Call:
            case Expr::Kind::ArrayLit:
                return 64u;
        }
        return 32u;
    }

    double read_elec_voltage(std::int32_t elec_idx) const noexcept {
        if (elec_idx < 0) return 0.0;
        const auto idx = static_cast<std::size_t>(elec_idx);
        if (idx < port_v.size()) return port_v[idx];
        if (internal_elec_v != nullptr && mod != nullptr) {
            const std::size_t ii = idx - mod->flat_ports.size();
            if (ii < internal_elec_v->size()) return (*internal_elec_v)[ii];
        }
        return 0.0;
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
                if (e->is_param_str && str_params != nullptr && mod != nullptr && e->var_id >= 0 &&
                    static_cast<std::size_t>(e->var_id) < mod->var_order.size()) {
                    if (auto sit = str_params->find(mod->var_order[static_cast<std::size_t>(e->var_id)]);
                        sit != str_params->end()) {
                        out.is_str = true;
                        out.sval = sit->second;
                        return out;
                    }
                }
                if (e->var_id >= 0 && flat_vars != nullptr &&
                    static_cast<std::size_t>(e->var_id) < flat_vars->size()) {
                    out = (*flat_vars)[static_cast<std::size_t>(e->var_id)];
                    if (!out.is_real && ctx_w > 0u) {
                        out.width = std::max(out.width, ctx_w);
                        out.uval = mask_width(out.uval, out.width);
                        out.rval = static_cast<double>(out.uval);
                    }
                    return out;
                }
                if (extra_vars != nullptr && !extra_vars->empty()) {
                    if (auto it = extra_vars->find(to_lower_str(e->text)); it != extra_vars->end()) {
                        out = it->second;
                        if (!out.is_real && ctx_w > 0u) {
                            out.width = std::max(out.width, ctx_w);
                            out.uval = mask_width(out.uval, out.width);
                            out.rval = static_cast<double>(out.uval);
                        }
                        return out;
                    }
                }
                if (str_params != nullptr && e->var_id < 0 && !str_params->empty()) {
                    if (auto sit = str_params->find(to_lower_str(e->text)); sit != str_params->end()) {
                        out.is_str = true;
                        out.sval = sit->second;
                        return out;
                    }
                }
                const std::uint32_t pw = port_width_by_pg(e->port_group_id);
                out.width = (ctx_w > 0u) ? std::max(ctx_w, pw) : pw;
                out.uval = mask_width(read_port_bits_by_pg(e->port_group_id), out.width);
                out.rval = static_cast<double>(out.uval);
                return out;
            }
            case Expr::Kind::BitSelect: {
                const int b = e->args.empty() ? 0 : static_cast<int>(std::llround(eval(e->args[0].get()).as_double()));
                if (e->is_array_var && mod != nullptr && e->var_id >= 0 &&
                    static_cast<std::size_t>(e->var_id) < mod->var_order.size()) {
                    const std::string& low = mod->var_order[static_cast<std::size_t>(e->var_id)];
                    if (extra_vars != nullptr) {
                        const std::string ekey = low + "[" + std::to_string(b) + "]";
                        if (auto eit = extra_vars->find(ekey); eit != extra_vars->end()) {
                            return eit->second;
                        }
                    }
                    if (auto vit = mod->vars.find(low); vit != mod->vars.end()) {
                        out.is_real = (vit->second.type == VarDecl::Type::Real || vit->second.type == VarDecl::Type::ParamReal);
                        out.width = out.is_real ? 64u : vit->second.width;
                    }
                    return out;
                }
                const std::uint64_t base = read_var_or_port(e);
                out.width = 1u;
                out.uval = (b >= 0 && b < 64) ? ((base >> static_cast<unsigned>(b)) & std::uint64_t{1}) : 0u;
                out.rval = static_cast<double>(out.uval);
                return out;
            }
            case Expr::Kind::PartSelect: {
                const std::uint64_t base = read_var_or_port(e);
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
                switch (e->un_op) {
                    case Expr::UnOp::Plus:
                        return v;
                    case Expr::UnOp::Minus:
                        if (v.is_real || ctx_w == 0u) { out.is_real = true; out.rval = -v.as_double(); return out; }
                        out.width = std::max(v.width, ctx_w);
                        out.uval = mask_width(static_cast<std::uint64_t>(0) - v.uval, out.width);
                        out.rval = -v.as_double();
                        return out;
                    case Expr::UnOp::LogNot:
                        out.width = 1u;
                        out.uval = v.as_bool() ? 0u : 1u;
                        out.rval = static_cast<double>(out.uval);
                        return out;
                    case Expr::UnOp::BitNot:
                        out.width = std::max(v.width, ctx_w);
                        out.uval = mask_width(~v.uval, out.width);
                        out.rval = static_cast<double>(out.uval);
                        return out;
                    case Expr::UnOp::None:
                        return out;
                }
                return out;
            }
            case Expr::Kind::Binary: {
                const Expr::BinOp op = e->bin_op;
                if (op == Expr::BinOp::Eq || op == Expr::BinOp::Ne || op == Expr::BinOp::Lt ||
                    op == Expr::BinOp::Le || op == Expr::BinOp::Gt || op == Expr::BinOp::Ge) {
                    const std::uint32_t cmp_w =
                        std::max(self_width(e->args[0].get()), self_width(e->args[1].get()));
                    const Val a = eval(e->args[0].get(), cmp_w);
                    const Val b = eval(e->args[1].get(), cmp_w);
                    bool res = false;
                    if (a.is_real || b.is_real) {
                        const double da = a.as_double();
                        const double db = b.as_double();
                        switch (op) {
                            case Expr::BinOp::Eq: res = (da == db); break;
                            case Expr::BinOp::Ne: res = (da != db); break;
                            case Expr::BinOp::Lt: res = (da < db); break;
                            case Expr::BinOp::Le: res = (da <= db); break;
                            case Expr::BinOp::Gt: res = (da > db); break;
                            case Expr::BinOp::Ge: res = (da >= db); break;
                            default: break;
                        }
                    } else {
                        const std::uint64_t ua = mask_width(a.uval, cmp_w);
                        const std::uint64_t ub = mask_width(b.uval, cmp_w);
                        switch (op) {
                            case Expr::BinOp::Eq: res = (ua == ub); break;
                            case Expr::BinOp::Ne: res = (ua != ub); break;
                            case Expr::BinOp::Lt: res = (ua < ub); break;
                            case Expr::BinOp::Le: res = (ua <= ub); break;
                            case Expr::BinOp::Gt: res = (ua > ub); break;
                            case Expr::BinOp::Ge: res = (ua >= ub); break;
                            default: break;
                        }
                    }
                    out.width = 1u;
                    out.uval = res ? 1u : 0u;
                    out.rval = static_cast<double>(out.uval);
                    return out;
                }
                if (op == Expr::BinOp::LogAnd || op == Expr::BinOp::LogOr) {
                    const bool a = eval(e->args[0].get()).as_bool();
                    const bool b = eval(e->args[1].get()).as_bool();
                    out.width = 1u;
                    out.uval = (op == Expr::BinOp::LogAnd ? (a && b) : (a || b)) ? 1u : 0u;
                    out.rval = static_cast<double>(out.uval);
                    return out;
                }
                const bool is_arith = (op == Expr::BinOp::Add || op == Expr::BinOp::Sub ||
                                       op == Expr::BinOp::Mul || op == Expr::BinOp::Div || op == Expr::BinOp::Mod);
                if (is_arith) {
                    const Val a0 = eval(e->args[0].get(), 0u);
                    const Val b0 = eval(e->args[1].get(), 0u);
                    if (a0.is_real || b0.is_real) {
                        const double da = a0.as_double();
                        const double db = b0.as_double();
                        out.is_real = true;
                        switch (op) {
                            case Expr::BinOp::Add: out.rval = da + db; break;
                            case Expr::BinOp::Sub: out.rval = da - db; break;
                            case Expr::BinOp::Mul: out.rval = da * db; break;
                            case Expr::BinOp::Div: out.rval = (db != 0.0) ? (da / db) : 0.0; break;
                            case Expr::BinOp::Mod: out.rval = (db != 0.0) ? std::fmod(da, db) : 0.0; break;
                            default: break;
                        }
                        out.uval = static_cast<std::uint64_t>(std::max(0.0, out.rval));
                        return out;
                    }
                }
                const bool is_shift = (op == Expr::BinOp::Shl || op == Expr::BinOp::Shr);
                const std::uint32_t op_w = std::max({ctx_w, self_width(e->args[0].get()), self_width(e->args[1].get())});
                const Val a = eval(e->args[0].get(), is_shift ? ctx_w : op_w);
                const Val b = eval(e->args[1].get(), is_shift ? 0u : op_w);
                if (a.is_real || b.is_real) {
                    const double da = a.as_double();
                    const double db = b.as_double();
                    out.is_real = true;
                    switch (op) {
                        case Expr::BinOp::Add: out.rval = da + db; break;
                        case Expr::BinOp::Sub: out.rval = da - db; break;
                        case Expr::BinOp::Mul: out.rval = da * db; break;
                        case Expr::BinOp::Div: out.rval = (db != 0.0) ? (da / db) : 0.0; break;
                        case Expr::BinOp::Mod: out.rval = (db != 0.0) ? std::fmod(da, db) : 0.0; break;
                        default: break;
                    }
                    out.uval = static_cast<std::uint64_t>(std::max(0.0, out.rval));
                    return out;
                }
                out.width = is_shift ? a.width : op_w;
                switch (op) {
                    case Expr::BinOp::Add: out.uval = mask_width(a.uval + b.uval, out.width); break;
                    case Expr::BinOp::Sub: out.uval = mask_width(a.uval - b.uval, out.width); break;
                    case Expr::BinOp::Mul: out.uval = mask_width(a.uval * b.uval, out.width); break;
                    case Expr::BinOp::Div: out.uval = (b.uval != 0u) ? mask_width(a.uval / b.uval, out.width) : 0u; break;
                    case Expr::BinOp::Mod: out.uval = (b.uval != 0u) ? mask_width(a.uval % b.uval, out.width) : 0u; break;
                    case Expr::BinOp::BitAnd: out.uval = mask_width(a.uval & b.uval, out.width); break;
                    case Expr::BinOp::BitOr: out.uval = mask_width(a.uval | b.uval, out.width); break;
                    case Expr::BinOp::BitXor: out.uval = mask_width(a.uval ^ b.uval, out.width); break;
                    case Expr::BinOp::Shl: out.uval = (b.uval >= 64u) ? 0u : mask_width(a.uval << b.uval, out.width); break;
                    case Expr::BinOp::Shr: out.uval = (b.uval >= 64u) ? 0u : (a.uval >> b.uval); break;
                    default: break;
                }
                out.rval = static_cast<double>(out.uval);
                return out;
            }
            case Expr::Kind::Ternary: {
                const bool cond = eval(e->args[0].get()).as_bool();
                return eval(cond ? e->args[1].get() : e->args[2].get(), ctx_w);
            }
            case Expr::Kind::Voltage: {
                out.is_real = true;
                out.rval = read_elec_voltage(e->v_p_elec) - read_elec_voltage(e->v_n_elec);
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
                auto arg_d = [&](std::size_t idx, double def_v = 0.0) -> double {
                    return (idx < e->args.size()) ? eval(e->args[idx].get()).as_double() : def_v;
                };
                switch (e->fn_id) {
                    case Expr::FnId::Temp: out.rval = 300.15; return out;
                    case Expr::FnId::Vt: out.rval = 1.380649e-23 * 300.15 / 1.602176634e-19; return out;
                    case Expr::FnId::ZeroNoise: out.rval = 0.0; return out;
                    case Expr::FnId::Abs: out.rval = std::abs(arg_d(0)); return out;
                    case Expr::FnId::Sqrt: out.rval = std::sqrt(std::max(0.0, arg_d(0))); return out;
                    case Expr::FnId::Exp:
                    case Expr::FnId::LimExp: out.rval = std::exp(std::clamp(arg_d(0), -80.0, 80.0)); return out;
                    case Expr::FnId::Ln: out.rval = std::log(std::max(1.0e-300, arg_d(0))); return out;
                    case Expr::FnId::Log10: out.rval = std::log10(std::max(1.0e-300, arg_d(0))); return out;
                    case Expr::FnId::Sin: out.rval = std::sin(arg_d(0)); return out;
                    case Expr::FnId::Cos: out.rval = std::cos(arg_d(0)); return out;
                    case Expr::FnId::Tan: out.rval = std::tan(arg_d(0)); return out;
                    case Expr::FnId::Asin: out.rval = std::asin(std::clamp(arg_d(0), -1.0, 1.0)); return out;
                    case Expr::FnId::Acos: out.rval = std::acos(std::clamp(arg_d(0), -1.0, 1.0)); return out;
                    case Expr::FnId::Atan: out.rval = std::atan(arg_d(0)); return out;
                    case Expr::FnId::Atan2: out.rval = std::atan2(arg_d(0), arg_d(1)); return out;
                    case Expr::FnId::Sinh: out.rval = std::sinh(std::clamp(arg_d(0), -80.0, 80.0)); return out;
                    case Expr::FnId::Cosh: out.rval = std::cosh(std::clamp(arg_d(0), -80.0, 80.0)); return out;
                    case Expr::FnId::Tanh: out.rval = std::tanh(arg_d(0)); return out;
                    case Expr::FnId::Pow: out.rval = std::pow(arg_d(0), arg_d(1)); return out;
                    case Expr::FnId::Min: out.rval = std::min(arg_d(0), arg_d(1)); return out;
                    case Expr::FnId::Max: out.rval = std::max(arg_d(0), arg_d(1)); return out;
                    case Expr::FnId::Floor: out.rval = std::floor(arg_d(0)); return out;
                    case Expr::FnId::Ceil: out.rval = std::ceil(arg_d(0)); return out;
                    case Expr::FnId::Hypot: out.rval = std::hypot(arg_d(0), arg_d(1)); return out;
                    case Expr::FnId::Rtoi: {
                        const double tv = std::trunc(arg_d(0));
                        out.is_real = false;
                        out.rval = tv;
                        out.uval = static_cast<std::uint64_t>(static_cast<std::int64_t>(tv));
                        return out;
                    }
                    case Expr::FnId::Itor: out.rval = arg_d(0); return out;
                    case Expr::FnId::Transition:
                    case Expr::FnId::Slew:
                    case Expr::FnId::Ddt:
                    case Expr::FnId::Idt:
                    case Expr::FnId::IdtMod:
                    case Expr::FnId::LaplaceNd:
                    case Expr::FnId::LaplaceNp:
                        break;
                    case Expr::FnId::Unknown:
                        if (!e->args.empty()) out.rval = arg_d(0);
                        return out;
                }

                /* Stateful Verilog-A analog operators */
                if (op_states != nullptr && e->call_site_id >= 0 &&
                    static_cast<std::size_t>(e->call_site_id) < op_states->size()) {
                    auto& st = (*op_states)[static_cast<std::size_t>(e->call_site_id)];
                    const double dt = is_tran ? std::max(0.0, abstime - prev_time_s) : 0.0;
                    if (e->fn_id == Expr::FnId::Transition) {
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
                    if (e->fn_id == Expr::FnId::Slew) {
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
                    if (e->fn_id == Expr::FnId::Ddt) {
                        const double x = arg_d(0);
                        if (ac_ddt_mode) {
                            out.rval = x;
                            return out;
                        }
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
                    if (e->fn_id == Expr::FnId::Idt || e->fn_id == Expr::FnId::IdtMod) {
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
                        if (e->fn_id == Expr::FnId::IdtMod && e->args.size() >= 3u) {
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
                    if (e->fn_id == Expr::FnId::LaplaceNd || e->fn_id == Expr::FnId::LaplaceNp) {
                        const double x = arg_d(0);
                        double num0 = 1.0, den0 = 1.0, den1 = 0.0, den2 = 0.0;
                        if (e->args.size() >= 2u && e->args[1]->kind == Expr::Kind::ArrayLit && !e->args[1]->args.empty()) {
                            num0 = eval(e->args[1]->args[0].get()).as_double();
                        }
                        if (e->args.size() >= 3u && e->args[2]->kind == Expr::Kind::ArrayLit) {
                            const auto& da = e->args[2]->args;
                            if (e->fn_id == Expr::FnId::LaplaceNd) {
                                if (da.size() >= 1u) den0 = eval(da[0].get()).as_double();
                                if (da.size() >= 2u) den1 = eval(da[1].get()).as_double();
                                if (da.size() >= 3u) den2 = eval(da[2].get()).as_double();
                            } else {
                                /* LRM 2.4 §4.5.13: pole pairs (re_k, im_k) represent factors (1 - s / p_k). */
                                std::vector<double> poly{1.0};
                                for (std::size_t pi = 0u; pi + 1u < da.size(); pi += 2u) {
                                    const double re = eval(da[pi].get()).as_double();
                                    const double im = eval(da[pi + 1u].get()).as_double();
                                    const double mag2 = re * re + im * im;
                                    if (mag2 <= 1.0e-30) continue;
                                    if (std::abs(im) <= 1.0e-12 * std::abs(re)) {
                                        /* Real pole factor: (1 - s/re). */
                                        const double c1 = -1.0 / re;
                                        std::vector<double> np(poly.size() + 1u, 0.0);
                                        for (std::size_t k = 0u; k < poly.size(); ++k) {
                                            np[k] += poly[k];
                                            np[k + 1u] += poly[k] * c1;
                                        }
                                        poly.swap(np);
                                    } else if (pi + 3u < da.size()) {
                                        /* Conjugate pair factor: 1 - (2*re/mag2)*s + (1/mag2)*s^2. */
                                        const double c1 = -2.0 * re / mag2;
                                        const double c2 = 1.0 / mag2;
                                        std::vector<double> np(poly.size() + 2u, 0.0);
                                        for (std::size_t k = 0u; k < poly.size(); ++k) {
                                            np[k] += poly[k];
                                            np[k + 1u] += poly[k] * c1;
                                            np[k + 2u] += poly[k] * c2;
                                        }
                                        poly.swap(np);
                                        pi += 2u;
                                    }
                                }
                                den0 = (poly.size() >= 1u) ? poly[0] : 1.0;
                                den1 = (poly.size() >= 2u) ? poly[1] : 0.0;
                                den2 = (poly.size() >= 3u) ? poly[2] : 0.0;
                            }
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

    std::uint64_t read_var_or_port(const Expr* e) const noexcept {
        if (const Val* vp = find_var_ptr(e); vp != nullptr) return vp->uval;
        return read_port_bits_by_pg(e->port_group_id);
    }
};

/* ==================== Stratified Initial-Block Scheduler ==================== */

struct VarStore {
    std::vector<Val> flat;
    std::unordered_map<std::string, Val> extra;
};

std::vector<DigitalSnapshot> presimulate_initials(
    const VamsModuleDef& mod,
    const VarStore& init_store,
    const std::unordered_map<std::string, std::string>& str_params) {
    struct Frame {
        std::vector<const Stmt*> seq;
        std::size_t idx{0u};
        const Stmt* repeat_stmt{nullptr};
    };
    struct PendingNba {
        std::int32_t var_id{-1};
        std::string target_low;
        Val value;
    };
    struct Waiter {
        std::string sig_low;
        bool posedge{false};
        bool negedge{false};
        std::int32_t var_id{-1};
        std::string target_low;
        Val value;
    };

    std::vector<Val> cur_flat = init_store.flat;
    std::unordered_map<std::string, Val> cur_extra = init_store.extra;
    EvalEnv env{};
    env.mod = &mod;
    env.flat_vars = &cur_flat;
    env.extra_vars = &cur_extra;
    env.str_params = &str_params;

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
            timeline.back().flat_vars = cur_flat;
            timeline.back().extra_vars = cur_extra;
            return;
        }
        if (!timeline.empty()) {
            const auto& prev_f = timeline.back().flat_vars;
            const auto& prev_e = timeline.back().extra_vars;
            bool changed = (prev_f.size() != cur_flat.size()) || (prev_e.size() != cur_extra.size());
            if (!changed) {
                for (std::size_t i = 0u; i < cur_flat.size(); ++i) {
                    const auto& a = prev_f[i];
                    const auto& b = cur_flat[i];
                    if (a.is_real != b.is_real || a.uval != b.uval || (b.is_real && a.rval != b.rval)) {
                        changed = true;
                        break;
                    }
                }
            }
            if (!changed && !cur_extra.empty()) {
                for (const auto& [k, v] : cur_extra) {
                    const auto pit = prev_e.find(k);
                    if (pit == prev_e.end() || pit->second.is_real != v.is_real ||
                        pit->second.uval != v.uval ||
                        (v.is_real && pit->second.rval != v.rval)) {
                        changed = true;
                        break;
                    }
                }
            }
            if (!changed) return;
        }
        timeline.push_back(DigitalSnapshot{t, cur_flat, cur_extra});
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

    auto assign_var = [&](std::int32_t var_id, const std::string& low, const Val& rhs) {
        Val old_v{};
        Val new_v{};
        bool had = false;
        if (var_id >= 0 && static_cast<std::size_t>(var_id) < cur_flat.size()) {
            auto& slot = cur_flat[static_cast<std::size_t>(var_id)];
            old_v = slot;
            had = true;
            if (slot.is_real) {
                slot.rval = rhs.as_double();
                slot.uval = static_cast<std::uint64_t>(std::max(0.0, slot.rval));
            } else {
                slot.uval = mask_width(
                    rhs.is_real ? static_cast<std::uint64_t>(std::max(0.0, rhs.rval)) : rhs.uval, slot.width);
                slot.rval = static_cast<double>(slot.uval);
            }
            new_v = slot;
        } else if (auto it = cur_extra.find(low); it != cur_extra.end()) {
            old_v = it->second;
            had = true;
            if (it->second.is_real) {
                it->second.rval = rhs.as_double();
                it->second.uval = static_cast<std::uint64_t>(std::max(0.0, it->second.rval));
            } else {
                it->second.uval = mask_width(
                    rhs.is_real ? static_cast<std::uint64_t>(std::max(0.0, rhs.rval)) : rhs.uval, it->second.width);
                it->second.rval = static_cast<double>(it->second.uval);
            }
            new_v = it->second;
        } else {
            cur_extra[low] = rhs;
            new_v = rhs;
        }
        if (had && !waiters.empty()) {
            const bool old_b = old_v.as_bool();
            const bool new_b = new_v.as_bool();
            if (old_b != new_b) {
                std::vector<Waiter> keep;
                for (auto& w : waiters) {
                    const bool match = (w.sig_low == low) &&
                                       ((w.posedge && !old_b && new_b) || (w.negedge && old_b && !new_b));
                    if (match) {
                        event_nba_q.push_back(PendingNba{w.var_id, w.target_low, w.value});
                    } else {
                        keep.push_back(std::move(w));
                    }
                }
                waiters.swap(keep);
            }
        }
    };

    auto lookup_id = [&](const std::string& low) -> std::int32_t {
        if (const auto it = mod.var_id_by_name.find(low); it != mod.var_id_by_name.end()) return it->second;
        return -1;
    };

    auto apply_assign_stmt = [&](const Stmt* st, const Val& rhs) {
        if (!st->lhs_concat.empty()) {
            const std::size_t nc = st->lhs_concat.size();
            for (std::size_t bi = 0u; bi < nc; ++bi) {
                Val bv{}; bv.width = 1u;
                bv.uval = (rhs.uval >> (nc - 1u - bi)) & std::uint64_t{1};
                bv.rval = static_cast<double>(bv.uval);
                const std::int32_t vid = (bi < st->lhs_concat_var_ids.size()) ? st->lhs_concat_var_ids[bi] : -1;
                const std::string& llow = (bi < st->lhs_concat_low.size()) ? st->lhs_concat_low[bi] : to_lower_str(st->lhs_concat[bi]);
                assign_var(vid, llow, bv);
            }
        } else if (st->lhs_bit_expr) {
            const std::string& low = st->lhs_low;
            const int bidx = static_cast<int>(std::llround(env.eval(st->lhs_bit_expr.get()).as_double()));
            if (st->lhs_var_id >= 0 && static_cast<std::size_t>(st->lhs_var_id) < mod.var_is_array.size() &&
                mod.var_is_array[static_cast<std::size_t>(st->lhs_var_id)] != 0u) {
                assign_var(-1, low + "[" + std::to_string(bidx) + "]", rhs);
            } else if (bidx >= 0 && bidx < 64) {
                Val cur_v{};
                if (st->lhs_var_id >= 0 && static_cast<std::size_t>(st->lhs_var_id) < cur_flat.size()) {
                    cur_v = cur_flat[static_cast<std::size_t>(st->lhs_var_id)];
                } else if (auto it = cur_extra.find(low); it != cur_extra.end()) {
                    cur_v = it->second;
                }
                const std::uint64_t m = std::uint64_t{1} << static_cast<unsigned>(bidx);
                if (rhs.as_bool()) cur_v.uval |= m; else cur_v.uval &= ~m;
                cur_v.rval = static_cast<double>(cur_v.uval);
                assign_var(st->lhs_var_id, low, cur_v);
            }
        } else {
            assign_var(st->lhs_var_id, st->lhs_low, rhs);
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
                    waiters.push_back(Waiter{to_lower_str(st->nba_event_sig), st->nba_posedge, st->nba_negedge, st->lhs_var_id, st->lhs_low, rhs});
                } else if (st->has_delay) {
                    const double dv = st->delay_expr ? env.eval(st->delay_expr.get()).as_double() : st->delay_val;
                    const double d_s = dv * mod.time_unit_s;
                    timed_nba_q.emplace_back(now_s + d_s, PendingNba{st->lhs_var_id, st->lhs_low, rhs});
                } else {
                    timed_nba_q.emplace_back(now_s, PendingNba{st->lhs_var_id, st->lhs_low, rhs});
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
                        const std::string pkey = to_lower_str(td.param_names[ai]);
                        assign_var(lookup_id(pkey), pkey, env.eval(st->task_args[ai].get()));
                    }
                    stk.push_back(Frame{{td.body.get()}, 0u, nullptr});
                }
                break;
            }
            default:
                break;
        }
    };

    const std::size_t max_guards = mod.has_periodic_always ? 60000u : 10000u;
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
                    assign_var(p.var_id, p.target_low, p.value);
                }
                continue;
            }
            /* 4. Timed NBAs at now_s in FIFO order. */
            bool ran_timed = false;
            std::vector<std::pair<double, PendingNba>> remaining_timed;
            for (auto& item : timed_nba_q) {
                if (item.first <= now_s + 1.0e-18) {
                    assign_var(item.second.var_id, item.second.target_low, item.second.value);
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
        if (!std::isfinite(next_t) || (mod.has_periodic_always && next_t > 0.25)) break;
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

VarStore build_initial_vars(
    const VamsModuleDef& mod,
    const core::VamsInstanceSpec& spec,
    std::unordered_map<std::string, std::string>& out_str_params) {
    out_str_params.clear();
    std::unordered_map<std::string, double> num_ovr;
    for (const auto& [k, v] : spec.num_params) num_ovr[to_lower_str(k)] = v;
    std::unordered_map<std::string, std::string> str_ovr;
    for (const auto& [k, v] : spec.str_params) str_ovr[to_lower_str(k)] = v;

    VarStore store{};
    store.flat.resize(mod.var_order.size());
    EvalEnv env{};
    env.mod = &mod;
    env.flat_vars = &store.flat;
    env.extra_vars = &store.extra;
    env.str_params = &out_str_params;
    env.vdd_volts = spec.vdd_volts;

    for (std::size_t vi = 0u; vi < mod.var_order.size(); ++vi) {
        const auto& key = mod.var_order[vi];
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
                store.extra[elem_key] = v;
            }
        }
        store.flat[vi] = v;
    }
    return store;
}

std::string format_display(const std::vector<std::unique_ptr<Expr>>& args, const EvalEnv& env) {
    if (args.empty()) return "\n";
    const Val v0 = env.eval(args[0].get());
    if (!v0.is_str) {
        std::ostringstream os;
        os << v0.as_double() << "\n";
        return os.str();
    }
    const std::string_view fmt = v0.sval;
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
                if (av.is_str) os << av.sval;
                else os << std::to_string(av.as_double());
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
        std::vector<UnknownId> branch_unks,
        std::vector<std::optional<UnknownId>> bound_internal_unks = {})
        : mod_(std::move(mod)),
          spec_(std::move(spec)),
          port_unks_(std::move(port_unks)),
          branch_unks_(std::move(branch_unks)),
          bound_internal_unks_(std::move(bound_internal_unks)),
          has_analog_(!mod_->analogs.empty()) {
        desc_.kind_id = "vams." + to_lower_str(mod_->name);
        desc_.display_name = "Verilog-AMS Module (" + mod_->name + ")";
        const std::size_t n_ports = mod_->flat_ports.size();
        port_names_low_.resize(n_ports);
        port_widths_.assign(n_ports, 1u);
        port_bit_pos_.assign(n_ports, 0u);
        dout_branch_map_.assign(n_ports, std::nullopt);
        std::unordered_map<std::string, std::size_t> width_counts;
        for (std::size_t pi = 0u; pi < n_ports; ++pi) {
            const auto& fb = mod_->flat_ports[pi];
            std::string pn = fb.base_name;
            if (fb.bit_index >= 0) pn += "[" + std::to_string(fb.bit_index) + "]";
            desc_.pins.push_back({pn, fb.is_output ? "output" : "port"});
            const std::string low = to_lower_str(fb.base_name);
            port_names_low_[pi] = low;
            port_bit_pos_[pi] = width_counts[low]++;
            if (!fb.is_output && (fb.is_wreal || fb.is_electrical)) {
                pure_digital_inputs_ = false;
            }
            if (!fb.is_output) {
                in_port_indices_.push_back(pi);
            }
            if (fb.bit_index == -1 && pi < port_unks_.size()) {
                port_unk_by_name_[low] = port_unks_[pi];
            }
            port_indices_by_name_[low].push_back(pi);
            const std::string dkey = "dout:" + std::to_string(fb.flat_idx);
            if (const auto bit = mod_->branch_by_key.find(dkey); bit != mod_->branch_by_key.end()) {
                dout_branch_map_[pi] = bit->second;
            }
        }
        for (std::size_t pi = 0u; pi < n_ports; ++pi) {
            port_widths_[pi] = width_counts[port_names_low_[pi]];
        }
        for (std::size_t ii = 0u; ii < mod_->internal_elec.size(); ++ii) {
            const std::string low = to_lower_str(mod_->internal_elec[ii]);
            internal_idx_by_name_[low] = ii;
            const bool is_bound = (ii < bound_internal_unks_.size() && bound_internal_unks_[ii].has_value());
            if (!is_bound) {
                has_unbound_internal_elec_ = true;
            }
        }
        elec_unks_.assign(n_ports + mod_->internal_elec.size(), std::nullopt);
        for (std::size_t pi = 0u; pi < n_ports && pi < port_unks_.size(); ++pi) {
            elec_unks_[pi] = port_unks_[pi];
        }
        for (std::size_t ii = 0u; ii < mod_->internal_elec.size() && ii < bound_internal_unks_.size(); ++ii) {
            elec_unks_[n_ports + ii] = bound_internal_unks_[ii];
        }
        out_var_ids_.assign(n_ports, -1);
        for (std::size_t pi = 0u; pi < n_ports; ++pi) {
            if (const auto vit = mod_->var_id_by_name.find(port_names_low_[pi]); vit != mod_->var_id_by_name.end()) {
                out_var_ids_[pi] = vit->second;
            }
        }
        var_is_dig_or_periodic_.assign(mod_->var_order.size(), 0u);
        for (std::size_t vi = 0u; vi < mod_->var_order.size(); ++vi) {
            if (const auto vit = mod_->vars.find(mod_->var_order[vi]); vit != mod_->vars.end()) {
                const auto vt = vit->second.type;
                if (vt == VarDecl::Type::Reg || vt == VarDecl::Type::Wire ||
                    (mod_->has_periodic_always &&
                     (vt == VarDecl::Type::Integer || vt == VarDecl::Type::Real))) {
                    var_is_dig_or_periodic_[vi] = 1u;
                }
            }
        }
        if (has_analog_) {
            for (std::size_t pi = 0u; pi < n_ports && pi < port_unks_.size(); ++pi) {
                const auto& fb = mod_->flat_ports[pi];
                if (fb.is_electrical && fb.bit_index == -1 && port_unks_[pi].has_value() &&
                    mod_->v_read_nodes.contains(port_names_low_[pi])) {
                    jac_vars_.push_back(JacVar{false, pi, *port_unks_[pi]});
                }
            }
            for (std::size_t ii = 0u; ii < mod_->internal_elec.size() && ii < bound_internal_unks_.size(); ++ii) {
                const std::string low = to_lower_str(mod_->internal_elec[ii]);
                if (bound_internal_unks_[ii].has_value() && mod_->v_read_nodes.contains(low)) {
                    jac_vars_.push_back(JacVar{true, ii, *bound_internal_unks_[ii]});
                }
            }
            if (!mod_->i_contrib_nodes.empty()) {
                for (const auto& nm : mod_->i_contrib_nodes) {
                    std::optional<UnknownId> row_unk;
                    std::int32_t elec_i = -1;
                    if (const auto eit = mod_->elec_idx_by_name.find(nm); eit != mod_->elec_idx_by_name.end()) {
                        elec_i = eit->second;
                        if (elec_i >= 0 && static_cast<std::size_t>(elec_i) < elec_unks_.size()) {
                            row_unk = elec_unks_[static_cast<std::size_t>(elec_i)];
                        }
                    }
                    if (row_unk.has_value() && elec_i >= 0) {
                        i_row_idx_[nm] = i_row_names_.size();
                        i_row_names_.push_back(nm);
                        i_row_unks_.push_back(*row_unk);
                        i_row_elec_.push_back(static_cast<std::size_t>(elec_i));
                    }
                }
            }
        }
        can_fast_digital_ = (!has_analog_ && pure_digital_inputs_ && mod_->cross_sites.empty() &&
                             !mod_->uses_abstime && !mod_->has_absdelta_always && !mod_->flat_comb.enabled);
        has_dout_regs_ = false;
        for (std::size_t pi = 0u; pi < n_ports; ++pi) {
            const auto& fb = mod_->flat_ports[pi];
            if (fb.is_output && !fb.is_electrical && !fb.is_wreal && dout_branch_map_[pi].has_value()) {
                has_dout_regs_ = true;
                break;
            }
        }
        cross_fired_buf_.assign(mod_->cross_sites.size(), std::uint8_t{0});
        port_v_buf_.assign(n_ports, 0.0);
        v_branch_vals_.assign(mod_->branches.size(), 0.0);
        v_branch_set_.assign(mod_->branches.size(), std::uint8_t{0});
        i_kcl_buf_.assign(elec_unks_.size(), 0.0);
        f0_secant_buf_.assign(mod_->internal_elec.size(), 0.0);
        fd_base_v_vals_.assign(mod_->branches.size(), 0.0);
        fd_base_v_set_.assign(mod_->branches.size(), std::uint8_t{0});
        fd_base_i_kcl_.assign(elec_unks_.size(), 0.0);
        probe_v_vals_.assign(mod_->branches.size(), 0.0);
        probe_v_set_.assign(mod_->branches.size(), std::uint8_t{0});
        probe_i_kcl_.assign(elec_unks_.size(), 0.0);
        q0_v_vals_.assign(mod_->branches.size(), 0.0);
        q0_v_set_.assign(mod_->branches.size(), std::uint8_t{0});
        q0_i_kcl_.assign(elec_unks_.size(), 0.0);
        probe_int_v_.assign(mod_->internal_elec.size(), 0.0);
        probe_port_v_.assign(n_ports, 0.0);
        probe_ops_.assign(mod_->analog_op_count, AnalogOpState{});
        saved_ops_buf_.assign(mod_->analog_op_count, AnalogOpState{});
        fd_base_ops_buf_.assign(mod_->analog_op_count, AnalogOpState{});
        fd_base_int_v_buf_.assign(mod_->internal_elec.size(), 0.0);
        fd_base_port_v_buf_.assign(n_ports, 0.0);
        fd_base_flat_vars_.resize(mod_->var_order.size());
        secant_base_vars_.resize(mod_->var_order.size());
        if (mod_->flat_comb.enabled) {
            flat_bits_.assign(mod_->flat_comb.net_count, 0u);
            cached_in_bits_.assign(mod_->flat_comb.in_port_nets.size(), 0u);
            cached_v_targets_.assign(branch_unks_.size(), 0.0);
        } else {
            cached_v_targets_.assign(branch_unks_.size(), 0.0);
            last_in_bits_.assign(in_port_indices_.size(), 0u);
            committed_in_bits_.assign(in_port_indices_.size(), 0u);
            committed_v_targets_.assign(branch_unks_.size(), 0.0);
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
        std::span<const std::optional<UnknownId>> bound_internal_unks,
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
            if (!bd.is_digital_out) {
                for (const auto& pu : port_unks) {
                    add_opt(br, pu);
                }
                for (const auto& bu : bound_internal_unks) {
                    add_opt(br, bu);
                }
            }
        }
        if (!mod.analogs.empty() && !mod.i_contrib_nodes.empty()) {
            std::vector<std::pair<std::string, UnknownId>> elec_nodes;
            for (std::size_t pi = 0u; pi < mod.flat_ports.size() && pi < port_unks.size(); ++pi) {
                const auto& fb = mod.flat_ports[pi];
                if (fb.is_electrical && fb.bit_index == -1 && port_unks[pi].has_value()) {
                    elec_nodes.emplace_back(to_lower_str(fb.base_name), *port_unks[pi]);
                }
            }
            for (std::size_t ii = 0u; ii < mod.internal_elec.size() && ii < bound_internal_unks.size(); ++ii) {
                if (bound_internal_unks[ii].has_value()) {
                    elec_nodes.emplace_back(to_lower_str(mod.internal_elec[ii]), *bound_internal_unks[ii]);
                }
            }
            for (const auto& [rname, runk] : elec_nodes) {
                if (!mod.i_contrib_nodes.contains(rname)) continue;
                for (const auto& [cname, cunk] : elec_nodes) {
                    (void)cname;
                    coords.emplace_back(runk.value, cunk.value);
                }
            }
        }
    }

    Diagnostic bind_slots(const core::CscPattern& pat) override {
        br_slots_.resize(branch_unks_.size());
        v_br_jac_slots_.assign(branch_unks_.size(), std::vector<std::optional<core::SlotId>>(jac_vars_.size(), std::nullopt));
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
            if (!bd.is_digital_out) {
                for (std::size_t ji = 0u; ji < jac_vars_.size(); ++ji) {
                    core::SlotId s{};
                    if (pat.find_slot(br.value, jac_vars_[ji].unk.value, s)) {
                        v_br_jac_slots_[bi][ji] = s;
                    }
                }
            }
        }
        i_jac_slots_.assign(i_row_unks_.size(), std::vector<std::optional<core::SlotId>>(jac_vars_.size(), std::nullopt));
        for (std::size_t ri = 0u; ri < i_row_unks_.size(); ++ri) {
            for (std::size_t ji = 0u; ji < jac_vars_.size(); ++ji) {
                core::SlotId s{};
                if (pat.find_slot(i_row_unks_[ri].value, jac_vars_[ji].unk.value, s)) {
                    i_jac_slots_[ri][ji] = s;
                }
            }
        }
        return Diagnostic::success();
    }

    Diagnostic evaluate(const EvalContext& ctx, StampTarget& target) override {
        const double thresh = 0.5 * spec_.vdd_volts;

        /* Zero-allocation cached fast path for pure combinational gate netlists (e.g. c432.v, c6288.v). */
        if (mod_->flat_comb.enabled) {
            const auto& fc = mod_->flat_comb;
            bool changed = !comb_cache_valid_;
            for (std::size_t i = 0u; i < fc.in_port_nets.size(); ++i) {
                const std::size_t pi = fc.in_port_nets[i].first;
                const std::uint8_t bit =
                    (pi < port_unks_.size() && port_unks_[pi].has_value() && port_unks_[pi]->value < ctx.x.size() &&
                     ctx.x[port_unks_[pi]->value] >= thresh)
                        ? std::uint8_t{1}
                        : std::uint8_t{0};
                if (changed || cached_in_bits_[i] != bit) {
                    changed = true;
                    cached_in_bits_[i] = bit;
                }
            }
            if (changed) {
                for (std::size_t i = 0u; i < fc.in_port_nets.size(); ++i) {
                    flat_bits_[fc.in_port_nets[i].second] = cached_in_bits_[i];
                }
                for (const auto& g : fc.gates) {
                    std::uint8_t res = 0u;
                    switch (g.op) {
                        case FlatGate::Op::Buf:
                            res = (g.in_cnt > 0u) ? flat_bits_[fc.gate_in_nets[g.in_off]] : 0u;
                            break;
                        case FlatGate::Op::Not:
                            res = (g.in_cnt > 0u) ? static_cast<std::uint8_t>(1u - flat_bits_[fc.gate_in_nets[g.in_off]]) : 1u;
                            break;
                        case FlatGate::Op::And:
                            res = 1u;
                            for (std::uint32_t k = 0u; k < g.in_cnt; ++k) res &= flat_bits_[fc.gate_in_nets[g.in_off + k]];
                            break;
                        case FlatGate::Op::Nand:
                            res = 1u;
                            for (std::uint32_t k = 0u; k < g.in_cnt; ++k) res &= flat_bits_[fc.gate_in_nets[g.in_off + k]];
                            res = static_cast<std::uint8_t>(1u - res);
                            break;
                        case FlatGate::Op::Or:
                            res = 0u;
                            for (std::uint32_t k = 0u; k < g.in_cnt; ++k) res |= flat_bits_[fc.gate_in_nets[g.in_off + k]];
                            break;
                        case FlatGate::Op::Nor:
                            res = 0u;
                            for (std::uint32_t k = 0u; k < g.in_cnt; ++k) res |= flat_bits_[fc.gate_in_nets[g.in_off + k]];
                            res = static_cast<std::uint8_t>(1u - res);
                            break;
                        case FlatGate::Op::Xor:
                            res = 0u;
                            for (std::uint32_t k = 0u; k < g.in_cnt; ++k) res ^= flat_bits_[fc.gate_in_nets[g.in_off + k]];
                            break;
                        case FlatGate::Op::Xnor:
                            res = 0u;
                            for (std::uint32_t k = 0u; k < g.in_cnt; ++k) res ^= flat_bits_[fc.gate_in_nets[g.in_off + k]];
                            res = static_cast<std::uint8_t>(1u - res);
                            break;
                    }
                    flat_bits_[g.out_net] = res;
                }
                for (const auto& [bi, nid] : fc.out_branch_nets) {
                    if (bi < cached_v_targets_.size()) {
                        cached_v_targets_[bi] = (flat_bits_[nid] != 0u) ? spec_.vdd_volts : 0.0;
                    }
                }
                comb_cache_valid_ = true;
            }
            stamp_voltage_branches(ctx, target, cached_v_targets_);
            has_trial_ = false;
            return Diagnostic::success();
        }

        const bool is_tran = (ctx.mode == AnalysisMode::Transient);
        if (can_fast_digital_ && is_tran && committed_fast_valid_ &&
            snapshot_index_at(ctx.time_s) == committed_snap_idx_ &&
            ctx.time_s + 1.0e-18 < committed_min_nba_due_) {
            bool same_inputs = true;
            for (std::size_t i = 0u; i < in_port_indices_.size(); ++i) {
                const std::size_t pi = in_port_indices_[i];
                const std::uint8_t bit =
                    (pi < port_unks_.size() && port_unks_[pi].has_value() && port_unks_[pi]->value < ctx.x.size() &&
                     ctx.x[port_unks_[pi]->value] >= thresh)
                        ? std::uint8_t{1}
                        : std::uint8_t{0};
                if (bit != committed_in_bits_[i]) {
                    same_inputs = false;
                    break;
                }
            }
            if (same_inputs) {
                stamp_voltage_branches(ctx, target, committed_v_targets_);
                fast_trial_active_ = true;
                fast_trial_time_ = ctx.time_s;
                has_trial_ = false;
                return Diagnostic::success();
            }
        }
        const bool can_seq_cache = (!has_analog_ && pure_digital_inputs_ && mod_->cross_sites.empty() && is_tran);
        if (can_seq_cache && seq_cache_valid_ && has_trial_ && ctx.time_s == last_eval_time_ &&
            committed_.last_time == last_committed_time_) {
            bool same_inputs = true;
            for (std::size_t i = 0u; i < in_port_indices_.size(); ++i) {
                const std::size_t pi = in_port_indices_[i];
                const std::uint8_t bit =
                    (pi < port_unks_.size() && port_unks_[pi].has_value() && port_unks_[pi]->value < ctx.x.size() &&
                     ctx.x[port_unks_[pi]->value] >= thresh)
                        ? std::uint8_t{1}
                        : std::uint8_t{0};
                if (bit != last_in_bits_[i]) {
                    same_inputs = false;
                    break;
                }
            }
            if (same_inputs) {
                stamp_voltage_branches(ctx, target, cached_v_targets_);
                fast_trial_active_ = false;
                return Diagnostic::success();
            }
        }
        fast_trial_active_ = false;

        const std::size_t n_ports = mod_->flat_ports.size();
        auto& port_v = port_v_buf_;
        for (std::size_t i = 0u; i < n_ports; ++i) {
            port_v[i] = (i < port_unks_.size() && port_unks_[i].has_value() && port_unks_[i]->value < ctx.x.size())
                            ? ctx.x[port_unks_[i]->value]
                            : 0.0;
        }

        State& next = next_buf_;
        if (!committed_.flat_vars.empty() || !next.flat_vars.empty()) {
            next.flat_vars = committed_.flat_vars;
        }
        if (!committed_.extra_vars.empty() || !next.extra_vars.empty()) {
            next.extra_vars = committed_.extra_vars;
        }
        if (!committed_.cross_states.empty() || !next.cross_states.empty()) {
            next.cross_states = committed_.cross_states;
        }
        if (!committed_.internal_elec_v.empty() || !next.internal_elec_v.empty()) {
            next.internal_elec_v = committed_.internal_elec_v;
        }
        if (!committed_.op_states.empty() || !next.op_states.empty()) {
            next.op_states = committed_.op_states;
        }
        if (!committed_.absdelta_last.empty() || !next.absdelta_last.empty()) {
            next.absdelta_last = committed_.absdelta_last;
        }
        if (!committed_.absdelta_init.empty() || !next.absdelta_init.empty()) {
            next.absdelta_init = committed_.absdelta_init;
        }
        if (!committed_.prev_port_bits.empty() || !next.prev_port_bits.empty()) {
            next.prev_port_bits = committed_.prev_port_bits;
        }
        next.prev_port_bits_init = committed_.prev_port_bits_init;
        if (!committed_.pending_nbas.empty() || !next.pending_nbas.empty()) {
            next.pending_nbas = committed_.pending_nbas;
        }
        next.last_time = committed_.last_time;
        next.initial_step_done = committed_.initial_step_done;
        next.pending_stdout.clear();
        next.pending_stderr.clear();
        next.fatal_message.clear();

        if (next.internal_elec_v.size() != mod_->internal_elec.size()) {
            next.internal_elec_v.assign(mod_->internal_elec.size(), 0.0);
        }
        for (std::size_t ii = 0u; ii < mod_->internal_elec.size() && ii < bound_internal_unks_.size(); ++ii) {
            if (bound_internal_unks_[ii].has_value() && bound_internal_unks_[ii]->value < ctx.x.size()) {
                next.internal_elec_v[ii] = ctx.x[bound_internal_unks_[ii]->value];
            }
        }
        if (next.op_states.size() != mod_->analog_op_count) {
            next.op_states.assign(mod_->analog_op_count, AnalogOpState{});
        }
        if (next.absdelta_init.size() != mod_->absdelta_count) {
            next.absdelta_last.assign(mod_->absdelta_count, 0.0);
            next.absdelta_init.assign(mod_->absdelta_count, false);
        }

        /* Overlay pre-simulated digital initial-block / periodic always# state at ctx.time_s. */
        bool any_digital_changed = false;
        auto& digital_changed = digital_changed_buf_;
        if (!timeline_.empty()) {
            digital_changed.clear();
            const std::size_t idx_prev = snapshot_index_at(committed_.last_time);
            const std::size_t idx_curr = snapshot_index_at(ctx.time_s);
            if (committed_.last_time < 0.0 || idx_curr != idx_prev) {
                const auto& snap_prev = timeline_[idx_prev];
                const auto& snap_curr = timeline_[idx_curr];
                for (std::size_t vi = 0u; vi < snap_curr.flat_vars.size() && vi < next.flat_vars.size(); ++vi) {
                    const Val& v = snap_curr.flat_vars[vi];
                    const bool is_dig_or_periodic = (vi < var_is_dig_or_periodic_.size() && var_is_dig_or_periodic_[vi] != 0u);
                    bool changed_in_timeline = false;
                    if (ctx.time_s > committed_.last_time && vi < snap_prev.flat_vars.size()) {
                        const Val& pv = snap_prev.flat_vars[vi];
                        if (pv.uval != v.uval || (v.is_real && pv.rval != v.rval)) {
                            changed_in_timeline = true;
                        } else if (idx_curr > idx_prev) {
                            for (std::size_t si = idx_prev + 1u; si <= idx_curr; ++si) {
                                const auto& sn = timeline_[si];
                                if (vi < sn.flat_vars.size()) {
                                    const Val& sv = sn.flat_vars[vi];
                                    if (sv.uval != pv.uval || (v.is_real && sv.rval != pv.rval)) {
                                        changed_in_timeline = true;
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    if (changed_in_timeline && is_dig_or_periodic) {
                        digital_changed.insert(mod_->var_order[vi]);
                        any_digital_changed = true;
                    }
                    if (changed_in_timeline || (is_dig_or_periodic && committed_.last_time < 0.0)) {
                        next.flat_vars[vi] = v;
                    }
                }
                if (!snap_curr.extra_vars.empty()) {
                    for (const auto& [k, v] : snap_curr.extra_vars) {
                        bool changed_in_timeline = false;
                        if (ctx.time_s > committed_.last_time) {
                            auto it_old = snap_prev.extra_vars.find(k);
                            const std::uint64_t old_u = (it_old != snap_prev.extra_vars.end()) ? it_old->second.uval : 0u;
                            const double old_r = (it_old != snap_prev.extra_vars.end()) ? it_old->second.rval : 0.0;
                            if (it_old == snap_prev.extra_vars.end() || old_u != v.uval || (v.is_real && old_r != v.rval)) {
                                changed_in_timeline = true;
                            } else if (idx_curr > idx_prev) {
                                for (std::size_t si = idx_prev + 1u; si <= idx_curr; ++si) {
                                    const auto& sn = timeline_[si];
                                    auto it_s = sn.extra_vars.find(k);
                                    if (it_s != sn.extra_vars.end() &&
                                        (it_s->second.uval != old_u || (v.is_real && it_s->second.rval != old_r))) {
                                        changed_in_timeline = true;
                                        break;
                                    }
                                }
                            }
                        }
                        if (changed_in_timeline) {
                            digital_changed.insert(k);
                            any_digital_changed = true;
                        }
                        if (changed_in_timeline || committed_.last_time < 0.0 || !next.extra_vars.contains(k)) {
                            next.extra_vars[k] = v;
                        }
                    }
                }
            }
        }

        EvalEnv env{};
        env.mod = mod_.get();
        env.flat_vars = &next.flat_vars;
        env.extra_vars = &next.extra_vars;
        env.str_params = &str_params_;
        env.port_v = port_v;
        env.vdd_volts = spec_.vdd_volts;
        env.abstime = ctx.time_s;
        env.prev_time_s = (committed_.last_time >= 0.0) ? committed_.last_time : ctx.time_s;
        env.is_tran = is_tran;
        env.cross_states = &next.cross_states;
        env.internal_elec_v = &next.internal_elec_v;
        env.op_states = &next.op_states;

        auto eval_assigns = [&](std::vector<double>* out_v_vals,
                                std::vector<std::uint8_t>* out_v_set,
                                bool update_internal) -> bool {
            bool any_var_changed = false;
            for (const auto& as : mod_->assigns) {
                const Val rv = env.eval(as.rhs.get());
                if (!as.lhs_concat.empty()) {
                    const std::size_t nc = as.lhs_concat.size();
                    for (std::size_t bi = 0u; bi < nc; ++bi) {
                        const std::uint64_t bit_v = (rv.uval >> (nc - 1u - bi)) & std::uint64_t{1};
                        bool drove_port = false;
                        const std::int32_t pg_id = (bi < as.lhs_concat_port_group_ids.size())
                                                       ? as.lhs_concat_port_group_ids[bi]
                                                       : -1;
                        if (pg_id >= 0 && static_cast<std::size_t>(pg_id) < mod_->port_groups.size()) {
                            for (std::size_t pi : mod_->port_groups[static_cast<std::size_t>(pg_id)].flat_indices) {
                                const auto& fb = mod_->flat_ports[pi];
                                if (fb.is_output && !fb.is_electrical) {
                                    if (out_v_vals != nullptr && out_v_set != nullptr &&
                                        pi < dout_branch_map_.size() && dout_branch_map_[pi].has_value()) {
                                        const std::size_t br_i = *dout_branch_map_[pi];
                                        if (br_i < out_v_vals->size()) {
                                            (*out_v_vals)[br_i] = (bit_v != 0u) ? spec_.vdd_volts : 0.0;
                                            (*out_v_set)[br_i] = 1u;
                                        }
                                    }
                                    drove_port = true;
                                }
                            }
                        }
                        if (!drove_port && update_internal) {
                            Val bv{};
                            bv.width = 1u;
                            bv.uval = bit_v;
                            bv.rval = static_cast<double>(bit_v);
                            const std::int32_t vid = (bi < as.lhs_concat_var_ids.size())
                                                         ? as.lhs_concat_var_ids[bi]
                                                         : -1;
                            const std::string& lk = (bi < as.lhs_concat_low.size())
                                                        ? as.lhs_concat_low[bi]
                                                        : as.lhs_concat[bi];
                            if (assign_var_diff(env, vid, lk, bv)) any_var_changed = true;
                        }
                    }
                    continue;
                }
                bool drove_port = false;
                if (as.lhs_port_group_id >= 0 &&
                    static_cast<std::size_t>(as.lhs_port_group_id) < mod_->port_groups.size()) {
                    for (std::size_t pi : mod_->port_groups[static_cast<std::size_t>(as.lhs_port_group_id)].flat_indices) {
                        const auto& fb = mod_->flat_ports[pi];
                        if (!fb.is_output) continue;
                        if (fb.is_wreal) {
                            if (out_v_vals != nullptr && out_v_set != nullptr &&
                                pi < dout_branch_map_.size() && dout_branch_map_[pi].has_value()) {
                                const std::size_t br_i = *dout_branch_map_[pi];
                                if (br_i < out_v_vals->size()) {
                                    (*out_v_vals)[br_i] = rv.as_double();
                                    (*out_v_set)[br_i] = 1u;
                                }
                            }
                            drove_port = true;
                        } else if (!fb.is_electrical) {
                            const std::size_t width = port_widths_[pi];
                            const std::size_t bpos = port_bit_pos_[pi];
                            const std::size_t shift = (width > bpos) ? (width - 1u - bpos) : 0u;
                            const bool high = ((rv.uval >> shift) & std::uint64_t{1}) != 0u;
                            if (out_v_vals != nullptr && out_v_set != nullptr &&
                                pi < dout_branch_map_.size() && dout_branch_map_[pi].has_value()) {
                                const std::size_t br_i = *dout_branch_map_[pi];
                                if (br_i < out_v_vals->size()) {
                                    (*out_v_vals)[br_i] = high ? spec_.vdd_volts : 0.0;
                                    (*out_v_set)[br_i] = 1u;
                                }
                            }
                            drove_port = true;
                        }
                    }
                }
                if (!drove_port && update_internal) {
                    if (assign_var_diff(env, as.lhs_var_id, as.lhs_low, rv)) any_var_changed = true;
                }
            }
            return any_var_changed;
        };

        auto drive_output_regs = [&](std::vector<double>& out_v_vals, std::vector<std::uint8_t>& out_v_set) {
            for (std::size_t pi = 0u; pi < n_ports; ++pi) {
                const auto& fb = mod_->flat_ports[pi];
                if (!(fb.is_output && (!fb.is_electrical || fb.is_wreal))) continue;
                if (pi >= dout_branch_map_.size() || !dout_branch_map_[pi].has_value()) continue;
                const std::size_t br_i = *dout_branch_map_[pi];
                if (br_i >= out_v_vals.size() || out_v_set[br_i] != 0u) continue;
                const Val* vp = nullptr;
                const std::int32_t vid = (pi < out_var_ids_.size()) ? out_var_ids_[pi] : -1;
                if (vid >= 0 && static_cast<std::size_t>(vid) < env.flat_vars->size()) {
                    vp = &(*env.flat_vars)[static_cast<std::size_t>(vid)];
                } else if (!env.extra_vars->empty()) {
                    if (const auto vit = env.extra_vars->find(port_names_low_[pi]); vit != env.extra_vars->end()) {
                        vp = &vit->second;
                    }
                }
                if (vp == nullptr) continue;
                if (fb.is_wreal) {
                    out_v_vals[br_i] = vp->as_double();
                } else {
                    const std::size_t width = port_widths_[pi];
                    const std::size_t bpos = port_bit_pos_[pi];
                    const std::size_t shift = (width > bpos) ? (width - 1u - bpos) : 0u;
                    const bool high = ((vp->uval >> shift) & std::uint64_t{1}) != 0u;
                    out_v_vals[br_i] = high ? spec_.vdd_volts : 0.0;
                }
                out_v_set[br_i] = 1u;
            }
        };

        /* Track port digital transitions and flush due NBAs for event-driven always blocks. */
        if (is_tran && !mod_->always_blocks.empty()) {
            auto& posedge_sigs = posedge_sigs_buf_;
            auto& negedge_sigs = negedge_sigs_buf_;
            auto& anychange_sigs = anychange_sigs_buf_;
            if (!posedge_sigs.empty()) posedge_sigs.clear();
            if (!negedge_sigs.empty()) negedge_sigs.clear();
            if (!anychange_sigs.empty()) anychange_sigs.clear();

            if (!mod_->assigns.empty()) {
                for (int ap = 0; ap < 4; ++ap) {
                    if (!eval_assigns(nullptr, nullptr, true)) break;
                }
                if (committed_.last_time >= 0.0) {
                    for (std::size_t vi = 0u; vi < env.flat_vars->size() && vi < committed_.flat_vars.size(); ++vi) {
                        const Val& cv = committed_.flat_vars[vi];
                        const Val& nv = (*env.flat_vars)[vi];
                        if (cv.uval != nv.uval || (nv.is_real && cv.rval != nv.rval)) {
                            const std::string& k = mod_->var_order[vi];
                            anychange_sigs.insert(k);
                            digital_changed.insert(k);
                            any_digital_changed = true;
                            const bool old_b = cv.as_bool();
                            const bool new_b = nv.as_bool();
                            if (!old_b && new_b) posedge_sigs.insert(k);
                            if (old_b && !new_b) negedge_sigs.insert(k);
                        }
                    }
                    if (!env.extra_vars->empty()) {
                        for (const auto& [k, nv] : *env.extra_vars) {
                            const auto cit = committed_.extra_vars.find(k);
                            if (cit == committed_.extra_vars.end()) continue;
                            if (cit->second.uval != nv.uval || (nv.is_real && cit->second.rval != nv.rval)) {
                                anychange_sigs.insert(k);
                                digital_changed.insert(k);
                                any_digital_changed = true;
                                const bool old_b = cit->second.as_bool();
                                const bool new_b = nv.as_bool();
                                if (!old_b && new_b) posedge_sigs.insert(k);
                                if (old_b && !new_b) negedge_sigs.insert(k);
                            }
                        }
                    }
                }
            }
            if (any_digital_changed) {
                anychange_sigs.insert(digital_changed.begin(), digital_changed.end());
            }

            if (next.prev_port_bits.size() != n_ports) {
                next.prev_port_bits.assign(n_ports, 0u);
                next.prev_port_bits_init = false;
            }
            for (std::size_t pi = 0u; pi < n_ports; ++pi) {
                const auto& fb = mod_->flat_ports[pi];
                const std::uint8_t bit = ((fb.flat_idx < port_v.size()) && (port_v[fb.flat_idx] >= thresh)) ? 1u : 0u;
                const std::uint8_t old_bit = next.prev_port_bits_init ? next.prev_port_bits[pi] : bit;
                if (old_bit != bit) {
                    const std::string& low = port_names_low_[pi];
                    if (old_bit == 0u && bit != 0u) posedge_sigs.insert(low);
                    if (old_bit != 0u && bit == 0u) negedge_sigs.insert(low);
                    anychange_sigs.insert(low);
                }
                next.prev_port_bits[pi] = bit;
            }
            next.prev_port_bits_init = true;

            for (const auto& k : digital_changed) {
                const Val* old_vp = nullptr;
                const Val* new_vp = nullptr;
                if (const auto vit = mod_->var_id_by_name.find(k); vit != mod_->var_id_by_name.end()) {
                    const auto vi = static_cast<std::size_t>(vit->second);
                    if (vi < committed_.flat_vars.size()) old_vp = &committed_.flat_vars[vi];
                    if (vi < env.flat_vars->size()) new_vp = &(*env.flat_vars)[vi];
                } else {
                    if (auto oit = committed_.extra_vars.find(k); oit != committed_.extra_vars.end()) old_vp = &oit->second;
                    if (auto nit = env.extra_vars->find(k); nit != env.extra_vars->end()) new_vp = &nit->second;
                }
                const bool old_b = old_vp ? old_vp->as_bool() : false;
                const bool new_b = new_vp ? new_vp->as_bool() : false;
                if (!old_b && new_b) posedge_sigs.insert(k);
                if (old_b && !new_b) negedge_sigs.insert(k);
            }

            auto apply_nba = [&](const PendingNba& pn,
                                 std::unordered_set<std::string>& out_any,
                                 std::unordered_set<std::string>& out_pos,
                                 std::unordered_set<std::string>& out_neg) {
                const Val* old_vp = get_var_ptr(env, pn.var_id, pn.target_low);
                const bool old_b = old_vp ? old_vp->as_bool() : false;
                const std::uint64_t old_u = old_vp ? old_vp->uval : 0u;
                if (pn.bit_index >= 0) {
                    const bool is_arr = (pn.var_id >= 0 && static_cast<std::size_t>(pn.var_id) < mod_->var_is_array.size() &&
                                         mod_->var_is_array[static_cast<std::size_t>(pn.var_id)] != 0u);
                    if (is_arr) {
                        assign_var_in_env(env, -1, pn.target_low + "[" + std::to_string(pn.bit_index) + "]", pn.value);
                    } else if (pn.bit_index < 64) {
                        Val cur_v = old_vp ? *old_vp : Val{};
                        const std::uint64_t mask = std::uint64_t{1} << static_cast<unsigned>(pn.bit_index);
                        if (pn.value.as_bool()) cur_v.uval |= mask; else cur_v.uval &= ~mask;
                        cur_v.rval = static_cast<double>(cur_v.uval);
                        assign_var_in_env(env, pn.var_id, pn.target_low, cur_v);
                    }
                } else {
                    assign_var_in_env(env, pn.var_id, pn.target_low, pn.value);
                }
                const Val* new_vp = get_var_ptr(env, pn.var_id, pn.target_low);
                const bool new_b = new_vp ? new_vp->as_bool() : false;
                const std::uint64_t new_u = new_vp ? new_vp->uval : 0u;
                if (old_b != new_b || old_u != new_u) {
                    out_any.insert(pn.target_low);
                    if (!old_b && new_b) out_pos.insert(pn.target_low);
                    if (old_b && !new_b) out_neg.insert(pn.target_low);
                }
            };

            /* Flush due NBAs scheduled from prior timepoints. */
            if (!next.pending_nbas.empty()) {
                std::vector<PendingNba> rem_nbas;
                for (auto& pn : next.pending_nbas) {
                    if (pn.due_time_s <= ctx.time_s + 1.0e-18) {
                        apply_nba(pn, anychange_sigs, posedge_sigs, negedge_sigs);
                    } else {
                        rem_nbas.push_back(std::move(pn));
                    }
                }
                next.pending_nbas.swap(rem_nbas);
            }

            /* Run event-driven always blocks with bounded fixpoint convergence. */
            if (!posedge_sigs.empty() || !negedge_sigs.empty() || !anychange_sigs.empty() ||
                mod_->has_absdelta_always || !next.pending_nbas.empty()) {
                for (std::size_t iter = 0u; iter < 16u; ++iter) {
                    auto& next_pos = next_pos_buf_;
                    auto& next_neg = next_neg_buf_;
                    auto& next_any = next_any_buf_;
                    if (!next_pos.empty()) next_pos.clear();
                    if (!next_neg.empty()) next_neg.clear();
                    if (!next_any.empty()) next_any.clear();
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
                                            if (ev.kind == EventAtom::Kind::SignalEdge) {
                                                if (ev.posedge && posedge_sigs.contains(ev.name_low)) hit = true;
                                                if (ev.negedge && negedge_sigs.contains(ev.name_low)) hit = true;
                                            } else if (ev.kind == EventAtom::Kind::VarChange) {
                                                if (anychange_sigs.contains(ev.name_low)) hit = true;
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
                                        const std::int32_t vid = (bi < st->lhs_concat_var_ids.size()) ? st->lhs_concat_var_ids[bi] : -1;
                                        const std::string& lk = (bi < st->lhs_concat_low.size()) ? st->lhs_concat_low[bi] : st->lhs_concat[bi];
                                        const std::uint64_t bit_v = (rhs.uval >> (nc - 1u - bi)) & std::uint64_t{1};
                                        Val bv{}; bv.width = 1u; bv.uval = bit_v; bv.rval = static_cast<double>(bit_v);
                                        assign_var_in_env(env, vid, lk, bv);
                                        next_any.insert(lk);
                                    }
                                } else if (st->lhs_bit_expr) {
                                    const int bidx = static_cast<int>(std::llround(env.eval(st->lhs_bit_expr.get()).as_double()));
                                    const bool is_arr = (st->lhs_var_id >= 0 &&
                                                         static_cast<std::size_t>(st->lhs_var_id) < mod_->var_is_array.size() &&
                                                         mod_->var_is_array[static_cast<std::size_t>(st->lhs_var_id)] != 0u);
                                    if (is_arr) {
                                        assign_var_in_env(env, -1, st->lhs_low + "[" + std::to_string(bidx) + "]", rhs);
                                        next_any.insert(st->lhs_low);
                                    } else if (bidx >= 0 && bidx < 64) {
                                        const Val* ov = get_var_ptr(env, st->lhs_var_id, st->lhs_low);
                                        Val cur_v = ov ? *ov : Val{};
                                        const std::uint64_t mask = std::uint64_t{1} << static_cast<unsigned>(bidx);
                                        if (rhs.as_bool()) cur_v.uval |= mask; else cur_v.uval &= ~mask;
                                        cur_v.rval = static_cast<double>(cur_v.uval);
                                        assign_var_in_env(env, st->lhs_var_id, st->lhs_low, cur_v);
                                        next_any.insert(st->lhs_low);
                                    }
                                } else {
                                    const Val* ov = get_var_ptr(env, st->lhs_var_id, st->lhs_low);
                                    const bool old_b = ov ? ov->as_bool() : false;
                                    assign_var_in_env(env, st->lhs_var_id, st->lhs_low, rhs);
                                    const Val* nv = get_var_ptr(env, st->lhs_var_id, st->lhs_low);
                                    const bool new_b = nv ? nv->as_bool() : false;
                                    next_any.insert(st->lhs_low);
                                    if (!old_b && new_b) next_pos.insert(st->lhs_low);
                                    if (old_b && !new_b) next_neg.insert(st->lhs_low);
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
                                        const std::int32_t vid = (bi < st->lhs_concat_var_ids.size()) ? st->lhs_concat_var_ids[bi] : -1;
                                        const std::string& lk = (bi < st->lhs_concat_low.size()) ? st->lhs_concat_low[bi] : st->lhs_concat[bi];
                                        next.pending_nbas.push_back(PendingNba{vid, lk, bv, ctx.time_s + std::max(0.0, d_s), -1});
                                    }
                                } else if (st->lhs_bit_expr) {
                                    const int bidx = static_cast<int>(std::llround(env.eval(st->lhs_bit_expr.get()).as_double()));
                                    next.pending_nbas.push_back(PendingNba{st->lhs_var_id, st->lhs_low, rhs, ctx.time_s + std::max(0.0, d_s), bidx});
                                } else {
                                    next.pending_nbas.push_back(PendingNba{st->lhs_var_id, st->lhs_low, rhs, ctx.time_s + std::max(0.0, d_s), -1});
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
                                        const std::string pkey = to_lower_str(td.param_names[ai]);
                                        const auto vit = mod_->var_id_by_name.find(pkey);
                                        const std::int32_t vid = (vit != mod_->var_id_by_name.end()) ? vit->second : -1;
                                        assign_var_in_env(env, vid, pkey, env.eval(st->task_args[ai].get()));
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
                    if (!next.pending_nbas.empty()) {
                        std::vector<PendingNba> still_pending;
                        for (auto& pn : next.pending_nbas) {
                            if (pn.due_time_s <= ctx.time_s + 1.0e-18) {
                                apply_nba(pn, next_any, next_pos, next_neg);
                            } else {
                                still_pending.push_back(std::move(pn));
                            }
                        }
                        next.pending_nbas.swap(still_pending);
                    }
                    if (!fired_any || (next_pos.empty() && next_neg.empty() && next_any.empty())) break;
                    posedge_sigs.swap(next_pos);
                    negedge_sigs.swap(next_neg);
                    anychange_sigs.swap(next_any);
                }
            }
        }

        /* Execute continuous assigns after always_blocks for pure digital modules; analog runs inside run_analog_pass. */
        if (!has_analog_) {
            std::fill(v_branch_set_.begin(), v_branch_set_.end(), std::uint8_t{0});
            (void)eval_assigns(&v_branch_vals_, &v_branch_set_, true);
            if (has_dout_regs_) drive_output_regs(v_branch_vals_, v_branch_set_);
        }

        /* Execute analog statements with transactional cross/timer/initial_step tracking. */
        auto& cross_fired = cross_fired_buf_;
        if (is_tran && !mod_->cross_sites.empty()) {
            std::fill(cross_fired.begin(), cross_fired.end(), std::uint8_t{0});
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
                        cross_fired[ci] = 1u;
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

        auto exec_analog_into = [&](bool emit_tasks,
                                    bool use_committed_absdelta,
                                    bool restore_ops,
                                    std::vector<double>& out_v_vals,
                                    std::vector<std::uint8_t>& out_v_set,
                                    std::vector<double>& out_i_kcl) {
            std::fill(out_v_set.begin(), out_v_set.end(), std::uint8_t{0});
            std::fill(out_i_kcl.begin(), out_i_kcl.end(), 0.0);
            if (!mod_->assigns.empty()) {
                (void)eval_assigns(&out_v_vals, &out_v_set, false);
            }
            if (has_dout_regs_) drive_output_regs(out_v_vals, out_v_set);
            if (restore_ops) {
                saved_ops_buf_ = *env.op_states;
            }
            auto exec_st = [&](auto&& self, const Stmt* st, int& loop_budget) -> void {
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
                                     static_cast<std::size_t>(ev.cross_site_id) < cross_fired.size() &&
                                     cross_fired[static_cast<std::size_t>(ev.cross_site_id)]) fired = true;
                            else if (ev.kind == EventAtom::Kind::AbsDelta && ev.absdelta_site_id >= 0 &&
                                     is_tran && ev.arg0 && ev.arg1) {
                                const std::size_t aid = static_cast<std::size_t>(ev.absdelta_site_id);
                                const auto& init_vec = use_committed_absdelta ? committed_.absdelta_init : next.absdelta_init;
                                const auto& last_vec = use_committed_absdelta ? committed_.absdelta_last : next.absdelta_last;
                                if (aid < init_vec.size()) {
                                    const double cur_v = env.eval(ev.arg0.get()).as_double();
                                    const double tol = std::max(1.0e-12, env.eval(ev.arg1.get()).as_double());
                                    if (!init_vec[aid] || std::abs(cur_v - last_vec[aid]) >= tol) {
                                        fired = true;
                                        if (emit_tasks) {
                                            next.absdelta_last[aid] = cur_v;
                                            next.absdelta_init[aid] = true;
                                        }
                                    }
                                }
                            } else if (ev.kind == EventAtom::Kind::VarChange && any_digital_changed &&
                                       digital_changed.contains(ev.name_low)) fired = true;
                        }
                        if (fired) {
                            for (const auto& c : st->body) self(self, c.get(), loop_budget);
                        }
                        break;
                    }
                    case Stmt::Kind::AssignBlocking: {
                        const Val rhs = env.eval(st->expr.get());
                        if (st->lhs_bit_expr) {
                            const bool is_arr = (st->lhs_var_id >= 0 &&
                                                 static_cast<std::size_t>(st->lhs_var_id) < mod_->var_is_array.size() &&
                                                 mod_->var_is_array[static_cast<std::size_t>(st->lhs_var_id)] != 0u);
                            if (is_arr) {
                                const int idx = static_cast<int>(std::llround(env.eval(st->lhs_bit_expr.get()).as_double()));
                                assign_var_in_env(env, -1, st->lhs_low + "[" + std::to_string(idx) + "]", rhs);
                                break;
                            }
                        }
                        assign_var_in_env(env, st->lhs_var_id, st->lhs_low, rhs);
                        break;
                    }
                    case Stmt::Kind::ContribV: {
                        const double val = env.eval(st->expr.get()).as_double();
                        if (st->contrib_branch_id >= 0 &&
                            static_cast<std::size_t>(st->contrib_branch_id) < out_v_vals.size()) {
                            const auto bi = static_cast<std::size_t>(st->contrib_branch_id);
                            out_v_vals[bi] = val;
                            out_v_set[bi] = 1u;
                        }
                        break;
                    }
                    case Stmt::Kind::ContribI: {
                        const double val = env.eval(st->expr.get()).as_double();
                        if (st->contrib_i_p >= 0 && static_cast<std::size_t>(st->contrib_i_p) < out_i_kcl.size()) {
                            out_i_kcl[static_cast<std::size_t>(st->contrib_i_p)] += val;
                        }
                        if (st->contrib_i_n >= 0 && static_cast<std::size_t>(st->contrib_i_n) < out_i_kcl.size()) {
                            out_i_kcl[static_cast<std::size_t>(st->contrib_i_n)] -= val;
                        }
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
                exec_st(exec_st, st.get(), budget);
            }
            if (restore_ops) {
                *env.op_states = saved_ops_buf_;
            }
        };

        const bool run_fd = has_analog_ && !jac_vars_.empty() &&
                            !(is_tran && i_row_unks_.empty() && has_unbound_internal_elec_);
        if (has_analog_) {
            bool already_ran_final = false;
            if (has_unbound_internal_elec_) {
                /* Relax unbound internal electrical nodes with scalar secant steps, reusing each base KCL pass. */
                const bool has_extra = !next.extra_vars.empty();
                const bool can_keep_single_pass =
                    !run_fd && !mod_->has_analog_systasks && !mod_->has_analog_absdelta;
                const bool defer_secant_base =
                    can_keep_single_pass && timeline_.empty() && mod_->always_blocks.empty() && mod_->assigns.empty();
                bool secant_base_saved = false;
                if (!defer_secant_base) {
                    secant_base_vars_ = next.flat_vars;
                    if (has_extra) secant_base_extra_ = next.extra_vars;
                    secant_base_saved = true;
                }
                for (int riter = 0; riter < 4; ++riter) {
                    if (riter > 0) {
                        next.flat_vars = secant_base_vars_;
                        if (has_extra) next.extra_vars = secant_base_extra_;
                    }
                    const bool try_single = (can_keep_single_pass && riter == 0);
                    exec_analog_into(false, false, !try_single, v_branch_vals_, v_branch_set_, i_kcl_buf_);
                    bool any_nonzero = false;
                    for (std::size_t ii = 0u; ii < mod_->internal_elec.size(); ++ii) {
                        if (ii < bound_internal_unks_.size() && bound_internal_unks_[ii].has_value()) continue;
                        const double f0 = i_kcl_buf_[n_ports + ii];
                        f0_secant_buf_[ii] = f0;
                        if (std::abs(f0) >= 1.0e-12) any_nonzero = true;
                    }
                    if (!any_nonzero) {
                        if (try_single) already_ran_final = true;
                        break;
                    }
                    if (!secant_base_saved) {
                        secant_base_vars_ = committed_.flat_vars;
                        if (has_extra) secant_base_extra_ = committed_.extra_vars;
                        secant_base_saved = true;
                    }
                    if (try_single) {
                        *env.op_states = committed_.op_states;
                    }
                    for (std::size_t ii = 0u; ii < mod_->internal_elec.size(); ++ii) {
                        if (ii < bound_internal_unks_.size() && bound_internal_unks_[ii].has_value()) continue;
                        const double f0 = f0_secant_buf_[ii];
                        if (std::abs(f0) < 1.0e-12) continue;
                        const double v0 = next.internal_elec_v[ii];
                        constexpr double dv = 1.0e-5;
                        next.internal_elec_v[ii] = v0 + dv;
                        next.flat_vars = secant_base_vars_;
                        if (has_extra) next.extra_vars = secant_base_extra_;
                        exec_analog_into(false, false, true, v_branch_vals_, v_branch_set_, i_kcl_buf_);
                        const double f1 = i_kcl_buf_[n_ports + ii];
                        const double g = (f1 - f0) / dv;
                        if (std::isfinite(g) && std::abs(g) > 1.0e-12) {
                            const double step = std::clamp(-f0 / g, -10.0, 10.0);
                            next.internal_elec_v[ii] = v0 + step;
                        } else {
                            next.internal_elec_v[ii] = v0;
                        }
                    }
                }
                if (!already_ran_final) {
                    next.flat_vars = secant_base_vars_;
                    if (has_extra) next.extra_vars = secant_base_extra_;
                }
            }
            if (!already_ran_final) {
                if (run_fd) {
                    fd_base_flat_vars_ = next.flat_vars;
                    if (!next.extra_vars.empty() || !fd_base_extra_vars_.empty()) {
                        fd_base_extra_vars_ = next.extra_vars;
                    }
                    fd_base_ops_buf_ = next.op_states;
                    fd_base_int_v_buf_ = next.internal_elec_v;
                    fd_base_port_v_buf_ = port_v;
                }
                exec_analog_into(true, false, false, v_branch_vals_, v_branch_set_, i_kcl_buf_);
                if (run_fd) {
                    fd_base_v_vals_ = v_branch_vals_;
                    fd_base_v_set_ = v_branch_set_;
                    fd_base_i_kcl_ = i_kcl_buf_;
                }
            }
        }

        if (is_tran) {
            if (initial_fire) next.initial_step_done = true;
            next.last_time = ctx.time_s;
        }
        std::swap(trial_, next_buf_);
        has_trial_ = true;

        /* Stamp voltage branches (both V(p,n) <+ expr and digital/wreal output bits). */
        for (std::size_t bi = 0u; bi < mod_->branches.size() && bi < branch_unks_.size(); ++bi) {
            const auto& bd = mod_->branches[bi];
            const UnknownId br = branch_unks_[bi];
            const double i_br = (br.value < ctx.x.size()) ? ctx.x[br.value] : 0.0;
            const double vp = (bd.port_p < port_v.size()) ? port_v[bd.port_p] : 0.0;
            const double vn = (bd.port_n.has_value() && *bd.port_n < port_v.size()) ? port_v[*bd.port_n] : 0.0;
            const double v_target = (bi < v_branch_set_.size() && v_branch_set_[bi] != 0u) ? v_branch_vals_[bi] : 0.0;
            if (can_seq_cache && bi < cached_v_targets_.size()) {
                cached_v_targets_[bi] = v_target;
            }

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

        if (can_seq_cache) {
            for (std::size_t i = 0u; i < in_port_indices_.size(); ++i) {
                const std::size_t pi = in_port_indices_[i];
                last_in_bits_[i] = (pi < port_v.size() && port_v[pi] >= thresh) ? std::uint8_t{1} : std::uint8_t{0};
            }
            last_eval_time_ = ctx.time_s;
            last_committed_time_ = committed_.last_time;
            seq_cache_valid_ = true;
        }

        /* Stamp current contributions I(p[,n]) <+ val directly into KCL on external ports and bound internal nodes. */
        if (has_analog_) {
            for (std::size_t ei = 0u; ei < elec_unks_.size() && ei < i_kcl_buf_.size(); ++ei) {
                if (elec_unks_[ei].has_value() && i_kcl_buf_[ei] != 0.0) {
                    (void)target.add_f(*elec_unks_[ei], i_kcl_buf_[ei]);
                }
            }
        }

        /* Analog finite-difference Jacobian (dF/dx) and AC ddt() capacitance (dQ/dx). */
        if (run_fd) {
            const std::size_t n_br = mod_->branches.size();
            const std::size_t n_irows = i_row_unks_.size();
            const std::size_t n_jv = jac_vars_.size();
            const bool is_ac = (ctx.mode == AnalysisMode::AcLinearize);
            const bool has_extra = !fd_base_extra_vars_.empty();

            probe_int_v_ = fd_base_int_v_buf_;
            probe_port_v_ = fd_base_port_v_buf_;
            probe_ops_ = fd_base_ops_buf_;
            env.flat_vars = &probe_flat_vars_;
            env.extra_vars = &probe_extra_vars_;
            env.port_v = probe_port_v_;
            env.cross_states = &trial_.cross_states;
            env.internal_elec_v = &probe_int_v_;
            env.op_states = &probe_ops_;

            if (is_ac) {
                df_v_flat_buf_.assign(n_br * n_jv, 0.0);
                df_i_flat_buf_.assign(n_irows * n_jv, 0.0);
            }

            auto run_probe = [&](bool ac_ddt, std::vector<double>& out_v, std::vector<std::uint8_t>& out_vs,
                                 std::vector<double>& out_i) {
                env.ac_ddt_mode = ac_ddt;
                probe_flat_vars_ = fd_base_flat_vars_;
                if (has_extra || !probe_extra_vars_.empty()) probe_extra_vars_ = fd_base_extra_vars_;
                probe_ops_ = fd_base_ops_buf_;
                exec_analog_into(false, true, false, out_v, out_vs, out_i);
            };

            constexpr double kFdStep = 1.0e-6;
            for (std::size_t ji = 0u; ji < n_jv; ++ji) {
                const auto& jv = jac_vars_[ji];
                if (jv.is_internal) {
                    probe_int_v_[jv.idx] = fd_base_int_v_buf_[jv.idx] + kFdStep;
                } else {
                    probe_port_v_[jv.idx] = fd_base_port_v_buf_[jv.idx] + kFdStep;
                }
                run_probe(false, probe_v_vals_, probe_v_set_, probe_i_kcl_);
                if (jv.is_internal) {
                    probe_int_v_[jv.idx] = fd_base_int_v_buf_[jv.idx];
                } else {
                    probe_port_v_[jv.idx] = fd_base_port_v_buf_[jv.idx];
                }
                for (std::size_t bi = 0u; bi < n_br && bi < v_br_jac_slots_.size(); ++bi) {
                    if (!v_br_jac_slots_[bi][ji].has_value()) continue;
                    const double v0 = fd_base_v_set_[bi] ? fd_base_v_vals_[bi] : 0.0;
                    const double v1 = probe_v_set_[bi] ? probe_v_vals_[bi] : 0.0;
                    const double dv_dx = (v1 - v0) / kFdStep;
                    if (is_ac) df_v_flat_buf_[bi * n_jv + ji] = dv_dx;
                    if (std::isfinite(dv_dx) && dv_dx != 0.0) {
                        (void)target.add_df(*v_br_jac_slots_[bi][ji], -dv_dx);
                    }
                }
                for (std::size_t ri = 0u; ri < n_irows; ++ri) {
                    if (!i_jac_slots_[ri][ji].has_value()) continue;
                    const std::size_t ei = i_row_elec_[ri];
                    const double di_dx = (probe_i_kcl_[ei] - fd_base_i_kcl_[ei]) / kFdStep;
                    if (is_ac) df_i_flat_buf_[ri * n_jv + ji] = di_dx;
                    if (std::isfinite(di_dx) && di_dx != 0.0) {
                        (void)target.add_df(*i_jac_slots_[ri][ji], di_dx);
                    }
                }
            }

            if (is_ac) {
                run_probe(true, q0_v_vals_, q0_v_set_, q0_i_kcl_);
                for (std::size_t ji = 0u; ji < n_jv; ++ji) {
                    const auto& jv = jac_vars_[ji];
                    if (jv.is_internal) {
                        probe_int_v_[jv.idx] = fd_base_int_v_buf_[jv.idx] + kFdStep;
                    } else {
                        probe_port_v_[jv.idx] = fd_base_port_v_buf_[jv.idx] + kFdStep;
                    }
                    run_probe(true, probe_v_vals_, probe_v_set_, probe_i_kcl_);
                    if (jv.is_internal) {
                        probe_int_v_[jv.idx] = fd_base_int_v_buf_[jv.idx];
                    } else {
                        probe_port_v_[jv.idx] = fd_base_port_v_buf_[jv.idx];
                    }
                    for (std::size_t bi = 0u; bi < n_br && bi < v_br_jac_slots_.size(); ++bi) {
                        if (!v_br_jac_slots_[bi][ji].has_value()) continue;
                        const double v0 = q0_v_set_[bi] ? q0_v_vals_[bi] : 0.0;
                        const double v1 = probe_v_set_[bi] ? probe_v_vals_[bi] : 0.0;
                        const double dq_v = ((v1 - v0) / kFdStep) - df_v_flat_buf_[bi * n_jv + ji];
                        if (std::isfinite(dq_v) && dq_v != 0.0) {
                            (void)target.add_dq(*v_br_jac_slots_[bi][ji], -dq_v);
                        }
                    }
                    for (std::size_t ri = 0u; ri < n_irows; ++ri) {
                        if (!i_jac_slots_[ri][ji].has_value()) continue;
                        const std::size_t ei = i_row_elec_[ri];
                        const double dq_i = ((probe_i_kcl_[ei] - q0_i_kcl_[ei]) / kFdStep) - df_i_flat_buf_[ri * n_jv + ji];
                        if (std::isfinite(dq_i) && dq_i != 0.0) {
                            (void)target.add_dq(*i_jac_slots_[ri][ji], dq_i);
                        }
                    }
                }
                env.ac_ddt_mode = false;
            }
        }

        return Diagnostic::success();
    }

    void commit_trial() noexcept override {
        if (fast_trial_active_) {
            committed_.last_time = fast_trial_time_;
            fast_trial_active_ = false;
            seq_cache_valid_ = false;
            return;
        }
        if (!has_trial_) return;
        if (!trial_.pending_stdout.empty()) {
            std::cout << trial_.pending_stdout;
            std::cout.flush();
        }
        if (!trial_.pending_stderr.empty()) {
            std::cerr << trial_.pending_stderr;
            std::cerr.flush();
        }
        std::swap(committed_, trial_);
        committed_.pending_stdout.clear();
        committed_.pending_stderr.clear();
        has_trial_ = false;
        seq_cache_valid_ = false;
        if (can_fast_digital_ && committed_.last_time >= 0.0) {
            committed_in_bits_ = last_in_bits_;
            committed_v_targets_ = cached_v_targets_;
            committed_snap_idx_ = snapshot_index_at(committed_.last_time);
            double min_due = std::numeric_limits<double>::infinity();
            for (const auto& pn : committed_.pending_nbas) {
                min_due = std::min(min_due, pn.due_time_s);
            }
            committed_min_nba_due_ = min_due;
            committed_fast_valid_ = true;
        } else {
            committed_fast_valid_ = false;
        }
    }

    void rollback_trial() noexcept override {
        has_trial_ = false;
        fast_trial_active_ = false;
        seq_cache_valid_ = false;
    }

    void reset_history() noexcept override {
        committed_.flat_vars = init_vars_.flat;
        committed_.extra_vars = init_vars_.extra;
        committed_.cross_states.assign(mod_->cross_sites.size(), CrossState{});
        committed_.internal_elec_v.assign(mod_->internal_elec.size(), 0.0);
        committed_.op_states.assign(mod_->analog_op_count, AnalogOpState{});
        committed_.absdelta_last.assign(mod_->absdelta_count, 0.0);
        committed_.absdelta_init.assign(mod_->absdelta_count, false);
        committed_.prev_port_bits.assign(mod_->flat_ports.size(), 0u);
        committed_.prev_port_bits_init = false;
        committed_.pending_nbas.clear();
        committed_.last_time = -1.0;
        committed_.initial_step_done = false;
        committed_.pending_stdout.clear();
        committed_.pending_stderr.clear();
        committed_.fatal_message.clear();
        has_trial_ = false;
        fast_trial_active_ = false;
        committed_fast_valid_ = false;
        committed_snap_idx_ = 0u;
        committed_min_nba_due_ = std::numeric_limits<double>::infinity();
        seq_cache_valid_ = false;
        comb_cache_valid_ = false;
        last_eval_time_ = -1.0;
        last_committed_time_ = -1.0;
    }

private:
    struct BranchSlots {
        std::optional<core::SlotId> p_br;
        std::optional<core::SlotId> n_br;
        std::optional<core::SlotId> br_p;
        std::optional<core::SlotId> br_n;
    };

    struct JacVar {
        bool is_internal{false};
        std::size_t idx{0u};
        UnknownId unk{};
    };

    struct PendingNba {
        std::int32_t var_id{-1};
        std::string target_low;
        Val value;
        double due_time_s{0.0};
        int bit_index{-1};
    };

    struct State {
        std::vector<Val> flat_vars;
        std::unordered_map<std::string, Val> extra_vars;
        std::vector<CrossState> cross_states;
        std::vector<double> internal_elec_v;
        std::vector<AnalogOpState> op_states;
        std::vector<double> absdelta_last;
        std::vector<bool> absdelta_init;
        std::vector<std::uint8_t> prev_port_bits;
        bool prev_port_bits_init{false};
        std::vector<PendingNba> pending_nbas;
        double last_time{-1.0};
        bool initial_step_done{false};
        std::string pending_stdout;
        std::string pending_stderr;
        std::string fatal_message;
    };

    void stamp_voltage_branches(
        const EvalContext& ctx,
        StampTarget& target,
        const std::vector<double>& v_targets) const {
        for (std::size_t bi = 0u; bi < mod_->branches.size() && bi < branch_unks_.size(); ++bi) {
            const auto& bd = mod_->branches[bi];
            const UnknownId br = branch_unks_[bi];
            const double i_br = (br.value < ctx.x.size()) ? ctx.x[br.value] : 0.0;
            const double vp =
                (bd.port_p < port_unks_.size() && port_unks_[bd.port_p].has_value() &&
                 port_unks_[bd.port_p]->value < ctx.x.size())
                    ? ctx.x[port_unks_[bd.port_p]->value]
                    : 0.0;
            const double vn =
                (bd.port_n.has_value() && *bd.port_n < port_unks_.size() && port_unks_[*bd.port_n].has_value() &&
                 port_unks_[*bd.port_n]->value < ctx.x.size())
                    ? ctx.x[port_unks_[*bd.port_n]->value]
                    : 0.0;
            const double v_target = (bi < v_targets.size()) ? v_targets[bi] : 0.0;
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
    }

    static const Val* get_var_ptr(const EvalEnv& env, std::int32_t var_id, const std::string& low) noexcept {
        if (var_id >= 0 && env.flat_vars != nullptr && static_cast<std::size_t>(var_id) < env.flat_vars->size()) {
            return &(*env.flat_vars)[static_cast<std::size_t>(var_id)];
        }
        if (env.extra_vars != nullptr && !env.extra_vars->empty()) {
            if (auto it = env.extra_vars->find(low); it != env.extra_vars->end()) return &it->second;
        }
        return nullptr;
    }

    static void assign_var_in_env(EvalEnv& env, std::int32_t var_id, const std::string& low, const Val& rhs) {
        if (var_id >= 0 && env.flat_vars != nullptr && static_cast<std::size_t>(var_id) < env.flat_vars->size()) {
            Val& slot = (*env.flat_vars)[static_cast<std::size_t>(var_id)];
            if (slot.is_real) {
                slot.rval = rhs.as_double();
                slot.uval = static_cast<std::uint64_t>(std::max(0.0, slot.rval));
            } else {
                slot.uval = mask_width(
                    rhs.is_real ? static_cast<std::uint64_t>(std::max(0.0, rhs.rval)) : rhs.uval, slot.width);
                slot.rval = static_cast<double>(slot.uval);
            }
            return;
        }
        if (auto it = env.extra_vars->find(low); it != env.extra_vars->end()) {
            if (it->second.is_real) {
                it->second.rval = rhs.as_double();
                it->second.uval = static_cast<std::uint64_t>(std::max(0.0, it->second.rval));
            } else {
                it->second.uval = mask_width(
                    rhs.is_real ? static_cast<std::uint64_t>(std::max(0.0, rhs.rval)) : rhs.uval, it->second.width);
                it->second.rval = static_cast<double>(it->second.uval);
            }
        } else {
            (*env.extra_vars)[low] = rhs;
        }
    }

    static bool assign_var_diff(EvalEnv& env, std::int32_t var_id, const std::string& low, const Val& rhs) {
        if (var_id >= 0 && env.flat_vars != nullptr && static_cast<std::size_t>(var_id) < env.flat_vars->size()) {
            Val& slot = (*env.flat_vars)[static_cast<std::size_t>(var_id)];
            const std::uint64_t old_u = slot.uval;
            const double old_r = slot.rval;
            const bool old_real = slot.is_real;
            if (slot.is_real) {
                slot.rval = rhs.as_double();
                slot.uval = static_cast<std::uint64_t>(std::max(0.0, slot.rval));
                return (old_real != slot.is_real) || (old_r != slot.rval);
            }
            slot.uval = mask_width(
                rhs.is_real ? static_cast<std::uint64_t>(std::max(0.0, rhs.rval)) : rhs.uval, slot.width);
            slot.rval = static_cast<double>(slot.uval);
            return (old_real != slot.is_real) || (old_u != slot.uval);
        }
        const auto oit = env.extra_vars->find(low);
        const bool had = (oit != env.extra_vars->end());
        const bool old_real = had ? oit->second.is_real : !rhs.is_real;
        const std::uint64_t old_u = had ? oit->second.uval : 0u;
        const double old_r = had ? oit->second.rval : 0.0;
        assign_var_in_env(env, -1, low, rhs);
        if (!had) return true;
        const Val& nv = (*env.extra_vars)[low];
        return (old_real != nv.is_real) || (nv.is_real ? (old_r != nv.rval) : (old_u != nv.uval));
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

    DeviceDescriptor desc_;
    std::shared_ptr<const VamsModuleDef> mod_;
    core::VamsInstanceSpec spec_;
    std::vector<std::optional<UnknownId>> port_unks_;
    std::vector<UnknownId> branch_unks_;
    std::vector<std::optional<UnknownId>> bound_internal_unks_;
    std::vector<std::optional<UnknownId>> elec_unks_;
    std::vector<BranchSlots> br_slots_;
    std::vector<JacVar> jac_vars_;
    std::vector<std::vector<std::optional<core::SlotId>>> v_br_jac_slots_;
    std::unordered_map<std::string, std::size_t> i_row_idx_;
    std::vector<std::string> i_row_names_;
    std::vector<UnknownId> i_row_unks_;
    std::vector<std::size_t> i_row_elec_;
    std::vector<std::vector<std::optional<core::SlotId>>> i_jac_slots_;
    std::vector<std::string> port_names_low_;
    std::vector<std::size_t> port_widths_;
    std::vector<std::size_t> port_bit_pos_;
    std::vector<std::optional<std::size_t>> dout_branch_map_;
    std::vector<std::int32_t> out_var_ids_;
    std::vector<std::uint8_t> var_is_dig_or_periodic_;
    std::vector<std::size_t> in_port_indices_;
    std::unordered_map<std::string, std::optional<UnknownId>> port_unk_by_name_;
    std::unordered_map<std::string, std::vector<std::size_t>> port_indices_by_name_;
    std::unordered_map<std::string, std::size_t> internal_idx_by_name_;
    std::vector<std::uint8_t> flat_bits_;
    std::vector<std::uint8_t> cached_in_bits_;
    std::vector<std::uint8_t> last_in_bits_;
    std::vector<double> cached_v_targets_;
    std::vector<std::uint8_t> committed_in_bits_;
    std::vector<double> committed_v_targets_;
    std::vector<double> port_v_buf_;
    std::vector<double> v_branch_vals_;
    std::vector<std::uint8_t> v_branch_set_;
    std::vector<double> i_kcl_buf_;
    std::vector<double> f0_secant_buf_;
    std::vector<double> fd_base_v_vals_;
    std::vector<std::uint8_t> fd_base_v_set_;
    std::vector<double> fd_base_i_kcl_;
    std::vector<double> probe_v_vals_;
    std::vector<std::uint8_t> probe_v_set_;
    std::vector<double> probe_i_kcl_;
    std::vector<double> q0_v_vals_;
    std::vector<std::uint8_t> q0_v_set_;
    std::vector<double> q0_i_kcl_;
    std::vector<double> probe_int_v_;
    std::vector<double> probe_port_v_;
    std::vector<AnalogOpState> probe_ops_;
    std::vector<AnalogOpState> saved_ops_buf_;
    std::vector<AnalogOpState> fd_base_ops_buf_;
    std::vector<double> fd_base_int_v_buf_;
    std::vector<double> fd_base_port_v_buf_;
    std::vector<Val> fd_base_flat_vars_;
    std::unordered_map<std::string, Val> fd_base_extra_vars_;
    std::vector<Val> probe_flat_vars_;
    std::unordered_map<std::string, Val> probe_extra_vars_;
    std::vector<Val> secant_base_vars_;
    std::unordered_map<std::string, Val> secant_base_extra_;
    std::vector<std::uint8_t> cross_fired_buf_;
    std::unordered_set<std::string> digital_changed_buf_;
    std::unordered_set<std::string> posedge_sigs_buf_;
    std::unordered_set<std::string> negedge_sigs_buf_;
    std::unordered_set<std::string> anychange_sigs_buf_;
    std::unordered_set<std::string> next_pos_buf_;
    std::unordered_set<std::string> next_neg_buf_;
    std::unordered_set<std::string> next_any_buf_;
    std::vector<double> df_v_flat_buf_;
    std::vector<double> df_i_flat_buf_;
    bool has_analog_{false};
    bool has_unbound_internal_elec_{false};
    bool pure_digital_inputs_{true};
    bool can_fast_digital_{false};
    bool has_dout_regs_{false};
    bool comb_cache_valid_{false};
    bool seq_cache_valid_{false};
    bool committed_fast_valid_{false};
    bool fast_trial_active_{false};
    std::size_t committed_snap_idx_{0u};
    double committed_min_nba_due_{std::numeric_limits<double>::infinity()};
    double fast_trial_time_{-1.0};
    double last_eval_time_{-1.0};
    double last_committed_time_{-1.0};
    VarStore init_vars_;
    std::unordered_map<std::string, std::string> str_params_;
    std::vector<DigitalSnapshot> timeline_;
    State next_buf_{};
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
    const double merge_eps = 1.0e-12 * std::max(1.0e-12, std::abs(t_stop - t_start));

    std::vector<double> ev_times;
    std::unordered_map<std::string, std::string> str_params;
    const auto init_vars = build_initial_vars(*mod, spec, str_params);
    const auto timeline = presimulate_initials(*mod, init_vars, str_params);
    for (const auto& sn : timeline) {
        if (sn.time_s > 0.0 && sn.time_s > t_start && sn.time_s <= t_stop) {
            ev_times.push_back(sn.time_s);
        }
    }

    for (const auto& td : mod->timer_sites) {
        if (td.period_s <= 0.0) {
            if (td.start_s > t_start && td.start_s <= t_stop) {
                ev_times.push_back(td.start_s);
            }
        } else {
            double t_ev = td.start_s;
            for (std::size_t k = 0u; k < 4096u && t_ev <= t_stop; ++k) {
                if (t_ev > t_start) ev_times.push_back(t_ev);
                t_ev += td.period_s;
            }
        }
    }

    std::sort(ev_times.begin(), ev_times.end());
    std::vector<double> uniq_ev;
    for (double t : ev_times) {
        if (uniq_ev.empty() || t - uniq_ev.back() > merge_eps) {
            uniq_ev.push_back(t);
        }
    }

    if (mod->analogs.empty()) {
        for (double t_ev : uniq_ev) {
            out_breakpoints.push_back(t_ev);
        }
        return;
    }

    bool has_analog_output = !mod->i_contrib_nodes.empty();
    for (const auto& bd : mod->branches) {
        if (!bd.is_digital_out) {
            has_analog_output = true;
            break;
        }
    }
    if (!has_analog_output) {
        for (double t_ev : uniq_ev) {
            out_breakpoints.push_back(t_ev);
        }
        return;
    }

    for (std::size_t i = 0u; i < uniq_ev.size(); ++i) {
        const double t_ev = uniq_ev[i];
        const double prev_t = (i > 0u) ? uniq_ev[i - 1u] : t_start;
        double local_gap = t_ev - prev_t;
        if (i + 1u < uniq_ev.size()) {
            local_gap = std::min(local_gap, uniq_ev[i + 1u] - t_ev);
        }
        const double delta = std::clamp(1.0e-4 * local_gap, 1.0e-15, 1.0e-11);
        if (local_gap <= 1.0e-6 && delta > 2.0 * merge_eps && t_ev - delta > t_start) {
            out_breakpoints.push_back(t_ev - delta);
        }
        out_breakpoints.push_back(t_ev);
    }
}

Diagnostic create_vams_device(
    const core::VamsInstanceSpec& spec,
    std::span<const std::optional<UnknownId>> port_unks,
    std::span<const UnknownId> branch_unks,
    std::vector<std::pair<std::uint32_t, std::uint32_t>>& out_coords,
    std::unique_ptr<Device>& out_dev,
    const core::Circuit* circuit) {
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
    std::vector<std::optional<UnknownId>> bound_internal_unks(mod->internal_elec.size(), std::nullopt);
    if (circuit != nullptr && !mod->internal_elec.empty()) {
        const std::string inst_prefix = to_lower_str(spec.id) + ".";
        std::unordered_map<std::string, core::NodeId> node_map;
        node_map.reserve(circuit->nodes.size());
        for (std::size_t ni = 0u; ni < circuit->nodes.size(); ++ni) {
            const std::string low = to_lower_str(circuit->nodes[ni]);
            if (low.starts_with(inst_prefix)) {
                node_map[low] = core::NodeId{static_cast<std::uint32_t>(ni)};
            }
        }
        for (std::size_t ii = 0u; ii < mod->internal_elec.size(); ++ii) {
            const std::string target_name = inst_prefix + to_lower_str(mod->internal_elec[ii]);
            if (const auto it = node_map.find(target_name); it != node_map.end()) {
                bound_internal_unks[ii] = (it->second.value == 0u)
                                              ? std::nullopt
                                              : std::optional<UnknownId>{UnknownId{it->second.value - 1u}};
            }
        }
    }
    VamsDevice::record_stencil(*mod, port_unks, branch_unks, bound_internal_unks, out_coords);
    std::vector<std::optional<UnknownId>> ports_vec(port_unks.begin(), port_unks.end());
    std::vector<UnknownId> br_vec(branch_unks.begin(), branch_unks.end());
    out_dev = std::make_unique<VamsDevice>(
        std::move(mod), spec, std::move(ports_vec), std::move(br_vec), std::move(bound_internal_unks));
    return Diagnostic::success();
}

}  // namespace spice::devices
