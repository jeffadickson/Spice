#include "mixed/mixed_parser.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <sstream>

namespace spice::mixed {

namespace {

using core::Diagnostic;
using core::StatusCode;

std::string to_lower_copy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim_copy(std::string s) {
    auto not_ws = [](unsigned char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), not_ws));
    s.erase(std::find_if(s.rbegin(), s.rend(), not_ws).base(), s.end());
    return s;
}

bool parse_spice_number(const std::string& raw, double& out_val) {
    std::string s = trim_copy(raw);
    if (s.empty()) return false;
    char* endp = nullptr;
    const double base = std::strtod(s.c_str(), &endp);
    if (endp == s.c_str() || !std::isfinite(base)) return false;
    const std::string suf = to_lower_copy(trim_copy(std::string(endp)));
    double scale = 1.0;
    if (suf.empty()) scale = 1.0;
    else if (suf.rfind("meg", 0u) == 0u) scale = 1.0e6;
    else if (suf.rfind("mil", 0u) == 0u) scale = 25.4e-6;
    else if (suf[0] == 't') scale = 1.0e12;
    else if (suf[0] == 'g') scale = 1.0e9;
    else if (suf[0] == 'k') scale = 1.0e3;
    else if (suf[0] == 'm') scale = 1.0e-3;
    else if (suf[0] == 'u') scale = 1.0e-6;
    else if (suf[0] == 'n') scale = 1.0e-9;
    else if (suf[0] == 'p') scale = 1.0e-12;
    else if (suf[0] == 'f') scale = 1.0e-15;
    else if (suf[0] == 'a') scale = 1.0e-18;
    else if (suf[0] == 's' || suf[0] == 'v' || suf[0] == 'h') scale = 1.0;
    else return false;
    out_val = base * scale;
    return std::isfinite(out_val);
}

/* Strip XSPICE port-type prefix such as %d(sig), %v(sig), %vd(p n) -> inner name(s). */
std::string strip_xspice_port_prefix(std::string tok) {
    tok = trim_copy(std::move(tok));
    if (tok.size() >= 3u && tok[0] == '%') {
        const std::size_t lp = tok.find('(');
        const std::size_t rp = tok.rfind(')');
        if (lp != std::string::npos && rp != std::string::npos && rp > lp + 1u) {
            return trim_copy(tok.substr(lp + 1u, rp - lp - 1u));
        }
    }
    return tok;
}

NetId get_or_create_net(
    const std::string& raw_name,
    DigitalEngine& engine,
    ParsedMixedSystem& sys,
    Logic4 init = Logic4::L0) {
    const std::string key = to_lower_copy(trim_copy(raw_name));
    if (const auto it = sys.nets.find(key); it != sys.nets.end()) return it->second;
    const NetId id = engine.add_net(key, init);
    sys.nets[key] = id;
    return id;
}

WrealId get_or_create_wreal(
    const std::string& raw_name,
    DigitalEngine& engine,
    ParsedMixedSystem& sys,
    double init = 0.0) {
    const std::string key = to_lower_copy(trim_copy(raw_name));
    if (const auto it = sys.wreals.find(key); it != sys.wreals.end()) return it->second;
    const WrealId id = engine.add_wreal(key, init);
    sys.wreals[key] = id;
    return id;
}

/* ============================ XSPICE Code Models ============================ */

struct XspiceModelDef {
    std::string type; /* lowercase: d_and, d_inv, d_dff, d_clock, adc_bridge, dac_bridge, ... */
    std::unordered_map<std::string, double> params;
};

struct XspicePortGroup {
    bool is_array{false};
    std::vector<std::string> items;
};

/* Tokenize an XSPICE `A` card keeping bracketed port vectors `[a b c]` intact. */
std::vector<XspicePortGroup> tokenize_xspice_a_card(const std::string& line) {
    std::vector<XspicePortGroup> out;
    std::size_t i = 0u;
    const std::size_t n = line.size();
    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(line[i]))) ++i;
        if (i >= n) break;
        if (line[i] == '[') {
            ++i;
            XspicePortGroup grp{};
            grp.is_array = true;
            std::string cur;
            int paren_depth = 0;
            while (i < n && (line[i] != ']' || paren_depth > 0)) {
                const char c = line[i++];
                if (c == '(') ++paren_depth;
                else if (c == ')' && paren_depth > 0) --paren_depth;
                if (std::isspace(static_cast<unsigned char>(c)) && paren_depth == 0) {
                    if (!cur.empty()) {
                        grp.items.push_back(strip_xspice_port_prefix(cur));
                        cur.clear();
                    }
                } else {
                    cur.push_back(c);
                }
            }
            if (!cur.empty()) grp.items.push_back(strip_xspice_port_prefix(cur));
            if (i < n && line[i] == ']') ++i;
            out.push_back(std::move(grp));
        } else {
            std::string tok;
            int paren_depth = 0;
            while (i < n) {
                const char c = line[i];
                if (c == '(') ++paren_depth;
                else if (c == ')' && paren_depth > 0) --paren_depth;
                if (std::isspace(static_cast<unsigned char>(c)) && paren_depth == 0) break;
                if (c == '[' && paren_depth == 0 && !tok.empty()) break;
                tok.push_back(c);
                ++i;
            }
            XspicePortGroup grp{};
            grp.is_array = false;
            grp.items.push_back(strip_xspice_port_prefix(tok));
            out.push_back(std::move(grp));
        }
    }
    return out;
}

double param_or(const XspiceModelDef& m, const std::string& key, double fallback) {
    const auto it = m.params.find(key);
    return (it != m.params.end()) ? it->second : fallback;
}

/* ============================ Verilog-AMS / SV-RNM Parser ============================ */

enum class VTokKind {
    Eof,
    Ident,
    Number,
    LParen,
    RParen,
    Semi,
    Comma,
    Eq,
    Le,      /* <= */
    Tilde,
    Bang,
    Amp,
    Pipe,
    Caret,
    Question,
    Colon,
    Plus,
    Minus,
    Star,
    Slash,
    Hash,
    At,
};

struct VTok {
    VTokKind kind{VTokKind::Eof};
    std::string text;
};

std::string strip_verilog_comments(const std::string& src) {
    std::string out;
    out.reserve(src.size());
    std::size_t i = 0u;
    const std::size_t n = src.size();
    while (i < n) {
        if (i + 1u < n && src[i] == '/' && src[i + 1u] == '/') {
            i += 2u;
            while (i < n && src[i] != '\n') ++i;
        } else if (i + 1u < n && src[i] == '/' && src[i + 1u] == '*') {
            i += 2u;
            while (i + 1u < n && !(src[i] == '*' && src[i + 1u] == '/')) ++i;
            if (i + 1u < n) i += 2u;
        } else {
            out.push_back(src[i++]);
        }
    }
    return out;
}

std::vector<VTok> tokenize_verilog(const std::string& src_in) {
    const std::string src = strip_verilog_comments(src_in);
    std::vector<VTok> toks;
    std::size_t i = 0u;
    const std::size_t n = src.size();
    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(src[i]))) ++i;
        if (i >= n) break;
        const char c = src[i];
        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
            std::size_t j = i + 1u;
            while (j < n && (std::isalnum(static_cast<unsigned char>(src[j])) || src[j] == '_' || src[j] == '$')) ++j;
            toks.push_back(VTok{VTokKind::Ident, src.substr(i, j - i)});
            i = j;
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) ||
            (c == '.' && i + 1u < n && std::isdigit(static_cast<unsigned char>(src[i + 1u])))) {
            std::size_t j = i;
            /* Support Verilog sized literals like 1'b0, 1'b1, 1'bx, 1'bz and floating literals like 1.5e-9. */
            while (j < n && (std::isalnum(static_cast<unsigned char>(src[j])) ||
                             src[j] == '.' || src[j] == '\'' || src[j] == '_')) {
                if ((src[j] == 'e' || src[j] == 'E') && j + 1u < n && (src[j + 1u] == '+' || src[j + 1u] == '-')) {
                    j += 2u;
                    continue;
                }
                ++j;
            }
            toks.push_back(VTok{VTokKind::Number, src.substr(i, j - i)});
            i = j;
            continue;
        }
        if (c == '<' && i + 1u < n && src[i + 1u] == '=') {
            toks.push_back(VTok{VTokKind::Le, "<="});
            i += 2u;
            continue;
        }
        VTokKind k = VTokKind::Eof;
        switch (c) {
            case '(': k = VTokKind::LParen; break;
            case ')': k = VTokKind::RParen; break;
            case ';': k = VTokKind::Semi; break;
            case ',': k = VTokKind::Comma; break;
            case '=': k = VTokKind::Eq; break;
            case '~': k = VTokKind::Tilde; break;
            case '!': k = VTokKind::Bang; break;
            case '&': k = VTokKind::Amp; break;
            case '|': k = VTokKind::Pipe; break;
            case '^': k = VTokKind::Caret; break;
            case '?': k = VTokKind::Question; break;
            case ':': k = VTokKind::Colon; break;
            case '+': k = VTokKind::Plus; break;
            case '-': k = VTokKind::Minus; break;
            case '*': k = VTokKind::Star; break;
            case '/': k = VTokKind::Slash; break;
            case '#': k = VTokKind::Hash; break;
            case '@': k = VTokKind::At; break;
            default: ++i; continue;
        }
        toks.push_back(VTok{k, std::string(1u, c)});
        ++i;
    }
    toks.push_back(VTok{VTokKind::Eof, ""});
    return toks;
}

/* Compiled real-valued AST node for `wreal` continuous assignments (evaluated only inside DigitalEngine callbacks). */
struct RealExpr {
    enum class Kind { Const, WrealRef, LogicTernary, Add, Sub, Mul, Div, Neg };
    Kind kind{Kind::Const};
    double const_val{0.0};
    WrealId wreal_ref{0};
    NetId cond_net{0};
    std::shared_ptr<RealExpr> lhs;
    std::shared_ptr<RealExpr> rhs;

    double eval(const DigitalEngine& eng) const noexcept {
        switch (kind) {
            case Kind::Const: return const_val;
            case Kind::WrealRef: return eng.wreal_value(wreal_ref);
            case Kind::LogicTernary: {
                const Logic4 v = eng.net_value(cond_net);
                if (v == Logic4::L1) return lhs->eval(eng);
                if (v == Logic4::L0) return rhs->eval(eng);
                return 0.5 * (lhs->eval(eng) + rhs->eval(eng));
            }
            case Kind::Add: return lhs->eval(eng) + rhs->eval(eng);
            case Kind::Sub: return lhs->eval(eng) - rhs->eval(eng);
            case Kind::Mul: return lhs->eval(eng) * rhs->eval(eng);
            case Kind::Div: {
                const double d = rhs->eval(eng);
                return (std::abs(d) > 1.0e-30) ? (lhs->eval(eng) / d) : 0.0;
            }
            case Kind::Neg: return -lhs->eval(eng);
        }
        return 0.0;
    }
};

class VerilogRnmParser {
public:
    VerilogRnmParser(
        std::vector<VTok> toks,
        DigitalEngine& engine,
        ParsedMixedSystem& sys)
        : toks_(std::move(toks)), engine_(engine), sys_(sys) {}

    Diagnostic parse_module() {
        if (!match_kw("module")) {
            return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected 'module' keyword");
        }
        if (peek().kind != VTokKind::Ident) {
            return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected module name");
        }
        sys_.name = advance().text;

        if (peek().kind == VTokKind::LParen) {
            advance();
            if (auto d = parse_port_list(); !d.ok()) return d;
        }
        if (!expect(VTokKind::Semi)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected ';' after module header");
        }

        while (peek().kind != VTokKind::Eof) {
            if (match_kw("endmodule")) {
                return Diagnostic::success();
            }
            if (peek().kind == VTokKind::Semi) {
                advance();
                continue;
            }
            if (peek_kw("input") || peek_kw("output") || peek_kw("inout") ||
                peek_kw("logic") || peek_kw("wire") || peek_kw("reg") ||
                peek_kw("wreal") || peek_kw("real")) {
                if (auto d = parse_net_decl(); !d.ok()) return d;
                continue;
            }
            if (match_kw("assign")) {
                if (auto d = parse_assign_stmt(); !d.ok()) return d;
                continue;
            }
            if (match_kw("always")) {
                if (auto d = parse_always_block(); !d.ok()) return d;
                continue;
            }
            if (peek_kw("and") || peek_kw("nand") || peek_kw("or") || peek_kw("nor") ||
                peek_kw("xor") || peek_kw("not") || peek_kw("buf")) {
                if (auto d = parse_gate_primitive(); !d.ok()) return d;
                continue;
            }
            return Diagnostic::error(
                StatusCode::InvalidArgument,
                "verilog_rnm: unsupported construct near '" + peek().text + "'");
        }
        return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: missing 'endmodule'");
    }

private:
    const VTok& peek(std::size_t off = 0u) const noexcept {
        const std::size_t idx = std::min(pos_ + off, toks_.size() - 1u);
        return toks_[idx];
    }

    const VTok& advance() noexcept {
        const VTok& t = peek();
        if (pos_ + 1u < toks_.size()) ++pos_;
        return t;
    }

    bool peek_kw(const char* kw) const noexcept {
        return peek().kind == VTokKind::Ident && to_lower_copy(peek().text) == kw;
    }

    bool match_kw(const char* kw) noexcept {
        if (peek_kw(kw)) {
            advance();
            return true;
        }
        return false;
    }

    bool expect(VTokKind k) noexcept {
        if (peek().kind == k) {
            advance();
            return true;
        }
        return false;
    }

    NetId ensure_const_net(Logic4 v) {
        const std::string key = std::string("__const_") + logic4_char(v);
        if (const auto it = sys_.nets.find(key); it != sys_.nets.end()) return it->second;
        const NetId id = engine_.add_net(key, v);
        sys_.nets[key] = id;
        return id;
    }

    NetId new_temp_net() {
        const std::string name = "__v_tmp_" + std::to_string(++tmp_counter_);
        const NetId id = engine_.add_net(name, Logic4::L0);
        sys_.nets[name] = id;
        return id;
    }

    Diagnostic parse_port_list() {
        bool current_is_wreal = false;
        while (peek().kind != VTokKind::RParen && peek().kind != VTokKind::Eof) {
            while (peek_kw("input") || peek_kw("output") || peek_kw("inout") ||
                   peek_kw("logic") || peek_kw("wire") || peek_kw("reg") ||
                   peek_kw("wreal") || peek_kw("real")) {
                const std::string kw = to_lower_copy(advance().text);
                if (kw == "wreal" || kw == "real") {
                    current_is_wreal = true;
                } else if (kw == "logic" || kw == "wire" || kw == "reg") {
                    current_is_wreal = false;
                }
            }
            if (peek().kind != VTokKind::Ident) {
                return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected port identifier");
            }
            const std::string name = to_lower_copy(advance().text);
            if (current_is_wreal) {
                get_or_create_wreal(name, engine_, sys_, 0.0);
            } else {
                get_or_create_net(name, engine_, sys_, Logic4::L0);
            }
            if (peek().kind == VTokKind::Comma) advance();
            else break;
        }
        if (!expect(VTokKind::RParen)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected ')' closing port list");
        }
        return Diagnostic::success();
    }

    Diagnostic parse_net_decl() {
        bool is_wreal = false;
        while (peek_kw("input") || peek_kw("output") || peek_kw("inout") ||
               peek_kw("logic") || peek_kw("wire") || peek_kw("reg") ||
               peek_kw("wreal") || peek_kw("real")) {
            const std::string kw = to_lower_copy(advance().text);
            if (kw == "wreal" || kw == "real") is_wreal = true;
        }
        while (peek().kind == VTokKind::Ident) {
            const std::string name = to_lower_copy(advance().text);
            if (is_wreal) {
                get_or_create_wreal(name, engine_, sys_, 0.0);
            } else {
                get_or_create_net(name, engine_, sys_, Logic4::L0);
            }
            if (peek().kind == VTokKind::Comma) advance();
            else break;
        }
        if (!expect(VTokKind::Semi)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected ';' after net declaration");
        }
        return Diagnostic::success();
    }

    /* Boolean expression parser compiling directly into DigitalEngine gates. */
    Diagnostic parse_logic_or(NetId& out_net) {
        if (auto d = parse_logic_xor(out_net); !d.ok()) return d;
        while (peek().kind == VTokKind::Pipe) {
            advance();
            NetId rhs{};
            if (auto d = parse_logic_xor(rhs); !d.ok()) return d;
            const NetId tmp = new_temp_net();
            engine_.add_gate("v_or_" + std::to_string(++gate_counter_), GateKind::Or, {out_net, rhs}, tmp, 0.0);
            out_net = tmp;
        }
        return Diagnostic::success();
    }

    Diagnostic parse_logic_xor(NetId& out_net) {
        if (auto d = parse_logic_and(out_net); !d.ok()) return d;
        while (peek().kind == VTokKind::Caret) {
            advance();
            NetId rhs{};
            if (auto d = parse_logic_and(rhs); !d.ok()) return d;
            const NetId tmp = new_temp_net();
            engine_.add_gate("v_xor_" + std::to_string(++gate_counter_), GateKind::Xor, {out_net, rhs}, tmp, 0.0);
            out_net = tmp;
        }
        return Diagnostic::success();
    }

    Diagnostic parse_logic_and(NetId& out_net) {
        if (auto d = parse_logic_unary(out_net); !d.ok()) return d;
        while (peek().kind == VTokKind::Amp) {
            advance();
            NetId rhs{};
            if (auto d = parse_logic_unary(rhs); !d.ok()) return d;
            const NetId tmp = new_temp_net();
            engine_.add_gate("v_and_" + std::to_string(++gate_counter_), GateKind::And, {out_net, rhs}, tmp, 0.0);
            out_net = tmp;
        }
        return Diagnostic::success();
    }

    Diagnostic parse_logic_unary(NetId& out_net) {
        if (peek().kind == VTokKind::Tilde || peek().kind == VTokKind::Bang) {
            advance();
            NetId sub{};
            if (auto d = parse_logic_unary(sub); !d.ok()) return d;
            const NetId tmp = new_temp_net();
            engine_.add_gate("v_not_" + std::to_string(++gate_counter_), GateKind::Not, {sub}, tmp, 0.0);
            out_net = tmp;
            return Diagnostic::success();
        }
        if (peek().kind == VTokKind::LParen) {
            advance();
            if (auto d = parse_logic_or(out_net); !d.ok()) return d;
            if (!expect(VTokKind::RParen)) {
                return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: missing ')' in logic expression");
            }
            return Diagnostic::success();
        }
        if (peek().kind == VTokKind::Number) {
            const std::string lit = to_lower_copy(advance().text);
            if (lit == "0" || lit == "1'b0") out_net = ensure_const_net(Logic4::L0);
            else if (lit == "1" || lit == "1'b1") out_net = ensure_const_net(Logic4::L1);
            else if (lit == "1'bx") out_net = ensure_const_net(Logic4::X);
            else if (lit == "1'bz") out_net = ensure_const_net(Logic4::Z);
            else return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: unsupported logic literal '" + lit + "'");
            return Diagnostic::success();
        }
        if (peek().kind == VTokKind::Ident) {
            const std::string name = to_lower_copy(advance().text);
            out_net = get_or_create_net(name, engine_, sys_, Logic4::L0);
            return Diagnostic::success();
        }
        return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: unexpected token in logic expression: '" + peek().text + "'");
    }

    /* Real-valued expression parser for `wreal` assignments. */
    Diagnostic parse_real_ternary(
        std::shared_ptr<RealExpr>& out_expr,
        std::vector<NetId>& sens_nets,
        std::vector<WrealId>& sens_wreals) {
        if (peek().kind == VTokKind::Ident && peek(1u).kind == VTokKind::Question) {
            const std::string cond_name = to_lower_copy(advance().text);
            advance(); /* '?' */
            const NetId cond_id = get_or_create_net(cond_name, engine_, sys_, Logic4::L0);
            sens_nets.push_back(cond_id);
            std::shared_ptr<RealExpr> hi_expr, lo_expr;
            if (auto d = parse_real_add(hi_expr, sens_nets, sens_wreals); !d.ok()) return d;
            if (!expect(VTokKind::Colon)) {
                return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected ':' in wreal ternary expression");
            }
            if (auto d = parse_real_ternary(lo_expr, sens_nets, sens_wreals); !d.ok()) return d;
            auto node = std::make_shared<RealExpr>();
            node->kind = RealExpr::Kind::LogicTernary;
            node->cond_net = cond_id;
            node->lhs = std::move(hi_expr);
            node->rhs = std::move(lo_expr);
            out_expr = std::move(node);
            return Diagnostic::success();
        }
        return parse_real_add(out_expr, sens_nets, sens_wreals);
    }

    Diagnostic parse_real_add(
        std::shared_ptr<RealExpr>& out_expr,
        std::vector<NetId>& sens_nets,
        std::vector<WrealId>& sens_wreals) {
        if (auto d = parse_real_mul(out_expr, sens_nets, sens_wreals); !d.ok()) return d;
        while (peek().kind == VTokKind::Plus || peek().kind == VTokKind::Minus) {
            const bool is_add = (advance().kind == VTokKind::Plus);
            std::shared_ptr<RealExpr> rhs;
            if (auto d = parse_real_mul(rhs, sens_nets, sens_wreals); !d.ok()) return d;
            auto node = std::make_shared<RealExpr>();
            node->kind = is_add ? RealExpr::Kind::Add : RealExpr::Kind::Sub;
            node->lhs = std::move(out_expr);
            node->rhs = std::move(rhs);
            out_expr = std::move(node);
        }
        return Diagnostic::success();
    }

    Diagnostic parse_real_mul(
        std::shared_ptr<RealExpr>& out_expr,
        std::vector<NetId>& sens_nets,
        std::vector<WrealId>& sens_wreals) {
        if (auto d = parse_real_unary(out_expr, sens_nets, sens_wreals); !d.ok()) return d;
        while (peek().kind == VTokKind::Star || peek().kind == VTokKind::Slash) {
            const bool is_mul = (advance().kind == VTokKind::Star);
            std::shared_ptr<RealExpr> rhs;
            if (auto d = parse_real_unary(rhs, sens_nets, sens_wreals); !d.ok()) return d;
            auto node = std::make_shared<RealExpr>();
            node->kind = is_mul ? RealExpr::Kind::Mul : RealExpr::Kind::Div;
            node->lhs = std::move(out_expr);
            node->rhs = std::move(rhs);
            out_expr = std::move(node);
        }
        return Diagnostic::success();
    }

    Diagnostic parse_real_unary(
        std::shared_ptr<RealExpr>& out_expr,
        std::vector<NetId>& sens_nets,
        std::vector<WrealId>& sens_wreals) {
        if (peek().kind == VTokKind::Minus) {
            advance();
            std::shared_ptr<RealExpr> sub;
            if (auto d = parse_real_unary(sub, sens_nets, sens_wreals); !d.ok()) return d;
            auto node = std::make_shared<RealExpr>();
            node->kind = RealExpr::Kind::Neg;
            node->lhs = std::move(sub);
            out_expr = std::move(node);
            return Diagnostic::success();
        }
        if (peek().kind == VTokKind::LParen) {
            advance();
            if (auto d = parse_real_ternary(out_expr, sens_nets, sens_wreals); !d.ok()) return d;
            if (!expect(VTokKind::RParen)) {
                return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: missing ')' in wreal expression");
            }
            return Diagnostic::success();
        }
        if (peek().kind == VTokKind::Number) {
            double val = 0.0;
            const std::string raw = advance().text;
            if (!parse_spice_number(raw, val)) {
                return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: invalid real literal '" + raw + "'");
            }
            auto node = std::make_shared<RealExpr>();
            node->kind = RealExpr::Kind::Const;
            node->const_val = val;
            out_expr = std::move(node);
            return Diagnostic::success();
        }
        if (peek().kind == VTokKind::Ident) {
            const std::string name = to_lower_copy(advance().text);
            const WrealId wid = get_or_create_wreal(name, engine_, sys_, 0.0);
            sens_wreals.push_back(wid);
            auto node = std::make_shared<RealExpr>();
            node->kind = RealExpr::Kind::WrealRef;
            node->wreal_ref = wid;
            out_expr = std::move(node);
            return Diagnostic::success();
        }
        return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: unexpected token in wreal expression: '" + peek().text + "'");
    }

    Diagnostic parse_assign_stmt() {
        double delay_s = 0.0;
        if (peek().kind == VTokKind::Hash) {
            advance();
            if (peek().kind != VTokKind::Number || !parse_spice_number(advance().text, delay_s) || delay_s < 0.0) {
                return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: invalid assign #delay");
            }
        }
        if (peek().kind != VTokKind::Ident) {
            return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected LHS net in assign");
        }
        const std::string lhs_name = to_lower_copy(advance().text);
        if (!expect(VTokKind::Eq)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected '=' in assign");
        }

        if (const auto wit = sys_.wreals.find(lhs_name); wit != sys_.wreals.end()) {
            const WrealId target = wit->second;
            std::shared_ptr<RealExpr> expr;
            std::vector<NetId> sens_nets;
            std::vector<WrealId> sens_wreals;
            if (auto d = parse_real_ternary(expr, sens_nets, sens_wreals); !d.ok()) return d;
            if (!expect(VTokKind::Semi)) {
                return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected ';' after wreal assign");
            }
            engine_.add_callback(
                "wreal_assign_" + lhs_name + "_" + std::to_string(++gate_counter_),
                std::move(sens_nets),
                std::move(sens_wreals),
                [target, expr, delay_s](DigitalEngine& eng, double now_s) {
                    eng.schedule_wreal(target, expr->eval(eng), now_s + delay_s);
                });
            return Diagnostic::success();
        }

        const NetId lhs_net = get_or_create_net(lhs_name, engine_, sys_, Logic4::L0);
        NetId rhs_net{};
        if (auto d = parse_logic_or(rhs_net); !d.ok()) return d;
        if (!expect(VTokKind::Semi)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected ';' after logic assign");
        }
        engine_.add_gate("v_assign_" + lhs_name + "_" + std::to_string(++gate_counter_),
                         GateKind::Buf, {rhs_net}, lhs_net, delay_s);
        return Diagnostic::success();
    }

    Diagnostic parse_always_block() {
        if (!expect(VTokKind::At) || !expect(VTokKind::LParen) || !match_kw("posedge")) {
            return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected 'always @(posedge <clk>)'");
        }
        if (peek().kind != VTokKind::Ident) {
            return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected clock net in posedge");
        }
        const NetId clk_net = get_or_create_net(advance().text, engine_, sys_, Logic4::L0);
        if (!expect(VTokKind::RParen)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected ')' after posedge clock");
        }

        auto parse_nba = [&]() -> Diagnostic {
            if (peek().kind != VTokKind::Ident) {
                return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected LHS register in always block");
            }
            const std::string q_name = to_lower_copy(advance().text);
            const NetId q_net = get_or_create_net(q_name, engine_, sys_, Logic4::L0);
            if (!expect(VTokKind::Le)) {
                return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected '<=' in posedge always block");
            }
            double delay_s = 0.0;
            if (peek().kind == VTokKind::Hash) {
                advance();
                if (peek().kind != VTokKind::Number || !parse_spice_number(advance().text, delay_s) || delay_s < 0.0) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: invalid non-blocking #delay");
                }
            }
            NetId d_net{};
            if (auto d = parse_logic_or(d_net); !d.ok()) return d;
            if (!expect(VTokKind::Semi)) {
                return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected ';' after non-blocking assignment");
            }
            engine_.add_dff("v_dff_" + q_name + "_" + std::to_string(++gate_counter_),
                            clk_net, d_net, q_net, std::nullopt, delay_s);
            return Diagnostic::success();
        };

        if (match_kw("begin")) {
            while (!match_kw("end")) {
                if (peek().kind == VTokKind::Eof) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: unterminated begin..end block");
                }
                if (auto d = parse_nba(); !d.ok()) return d;
            }
            return Diagnostic::success();
        }
        return parse_nba();
    }

    Diagnostic parse_gate_primitive() {
        const std::string gkw = to_lower_copy(advance().text);
        GateKind kind = GateKind::Buf;
        if (gkw == "and") kind = GateKind::And;
        else if (gkw == "nand") kind = GateKind::Nand;
        else if (gkw == "or") kind = GateKind::Or;
        else if (gkw == "nor") kind = GateKind::Nor;
        else if (gkw == "xor") kind = GateKind::Xor;
        else if (gkw == "not") kind = GateKind::Not;
        else kind = GateKind::Buf;

        double delay_s = 0.0;
        if (peek().kind == VTokKind::Hash) {
            advance();
            if (peek().kind != VTokKind::Number || !parse_spice_number(advance().text, delay_s) || delay_s < 0.0) {
                return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: invalid gate #delay");
            }
        }
        std::string inst_id = gkw + "_" + std::to_string(++gate_counter_);
        if (peek().kind == VTokKind::Ident) inst_id = advance().text;

        if (!expect(VTokKind::LParen)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected '(' in gate instantiation");
        }
        std::vector<NetId> ports;
        while (peek().kind != VTokKind::RParen && peek().kind != VTokKind::Eof) {
            if (peek().kind != VTokKind::Ident) {
                return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: expected port net in gate instantiation");
            }
            ports.push_back(get_or_create_net(advance().text, engine_, sys_, Logic4::L0));
            if (peek().kind == VTokKind::Comma) advance();
            else break;
        }
        if (!expect(VTokKind::RParen) || !expect(VTokKind::Semi) || ports.size() < 2u) {
            return Diagnostic::error(StatusCode::InvalidArgument, "verilog_rnm: malformed gate instantiation");
        }
        const NetId out_net = ports[0];
        std::vector<NetId> in_nets(ports.begin() + 1, ports.end());
        engine_.add_gate(inst_id, kind, std::move(in_nets), out_net, delay_s);
        return Diagnostic::success();
    }

    std::vector<VTok> toks_;
    std::size_t pos_{0};
    DigitalEngine& engine_;
    ParsedMixedSystem& sys_;
    std::size_t tmp_counter_{0};
    std::size_t gate_counter_{0};
};

}  // namespace

Diagnostic parse_xspice_mixed_netlist(
    const std::string& netlist_text,
    const std::unordered_map<std::string, core::NodeId>& analog_node_lookup,
    DigitalEngine& engine,
    ParsedMixedSystem& out_system) {
    out_system.name = "xspice_mixed";
    std::unordered_map<std::string, XspiceModelDef> models;
    std::vector<std::pair<std::size_t, std::string>> a_lines;

    std::istringstream iss(netlist_text);
    std::string raw_line;
    std::size_t line_no = 0u;
    while (std::getline(iss, raw_line)) {
        ++line_no;
        if (!raw_line.empty() && raw_line.back() == '\r') raw_line.pop_back();
        const std::string line = trim_copy(raw_line);
        if (line.empty() || line[0] == '*' || line[0] == ';') continue;

        const std::string lower = to_lower_copy(line);
        if (lower.rfind(".model", 0u) == 0u) {
            std::string body = trim_copy(line.substr(6u));
            std::string normalized;
            normalized.reserve(body.size() + 8u);
            for (char c : body) {
                if (c == '(' || c == ')' || c == ',') normalized.push_back(' ');
                else normalized.push_back(c);
            }
            std::istringstream ms(normalized);
            std::string mname, mtype;
            if (!(ms >> mname >> mtype)) {
                return Diagnostic::error(
                    StatusCode::InvalidArgument,
                    "xspice line " + std::to_string(line_no) + ": .MODEL requires <name> <type>");
            }
            XspiceModelDef def{};
            def.type = to_lower_copy(mtype);
            std::string kv;
            while (ms >> kv) {
                const std::size_t eq = kv.find('=');
                if (eq == std::string::npos) continue;
                const std::string pk = to_lower_copy(trim_copy(kv.substr(0u, eq)));
                const std::string pv = trim_copy(kv.substr(eq + 1u));
                double val = 0.0;
                if (parse_spice_number(pv, val)) {
                    def.params[pk] = val;
                }
            }
            models[to_lower_copy(mname)] = std::move(def);
        } else if (lower[0] == 'a') {
            a_lines.emplace_back(line_no, line);
        }
    }

    for (const auto& [ln, line] : a_lines) {
        const auto groups = tokenize_xspice_a_card(line);
        if (groups.size() < 3u || groups.front().items.empty() || groups.back().items.empty()) {
            return Diagnostic::error(
                StatusCode::InvalidArgument,
                "xspice line " + std::to_string(ln) + ": malformed A-element card");
        }
        const std::string inst_id = groups.front().items.front();
        const std::string model_key = to_lower_copy(groups.back().items.front());
        const auto mit = models.find(model_key);
        if (mit == models.end()) {
            return Diagnostic::error(
                StatusCode::InvalidArgument,
                "xspice line " + std::to_string(ln) + ": unknown XSPICE model '" + model_key + "'");
        }
        const XspiceModelDef& m = mit->second;

        auto gate_delay = [&]() -> double {
            if (m.params.count("delay")) return std::max(0.0, param_or(m, "delay", 0.0));
            const double rd = param_or(m, "rise_delay", 0.0);
            const double fd = param_or(m, "fall_delay", rd);
            return std::max(0.0, 0.5 * (rd + fd));
        };

        auto lower_gate = [&](GateKind kind) -> Diagnostic {
            if (groups.size() < 4u) {
                return Diagnostic::error(
                    StatusCode::InvalidArgument,
                    "xspice line " + std::to_string(ln) + ": gate A-element requires inputs, output, and model");
            }
            std::vector<NetId> inputs;
            for (const auto& in_name : groups[1].items) {
                inputs.push_back(get_or_create_net(in_name, engine, out_system, Logic4::L0));
            }
            if (inputs.empty() || groups[2].items.empty()) {
                return Diagnostic::error(StatusCode::InvalidArgument, "xspice: empty gate port list");
            }
            const NetId out_net = get_or_create_net(groups[2].items.front(), engine, out_system, Logic4::L0);
            engine.add_gate(inst_id, kind, std::move(inputs), out_net, gate_delay());
            return Diagnostic::success();
        };

        if (m.type == "d_and") {
            if (auto d = lower_gate(GateKind::And); !d.ok()) return d;
        } else if (m.type == "d_nand") {
            if (auto d = lower_gate(GateKind::Nand); !d.ok()) return d;
        } else if (m.type == "d_or") {
            if (auto d = lower_gate(GateKind::Or); !d.ok()) return d;
        } else if (m.type == "d_nor") {
            if (auto d = lower_gate(GateKind::Nor); !d.ok()) return d;
        } else if (m.type == "d_xor") {
            if (auto d = lower_gate(GateKind::Xor); !d.ok()) return d;
        } else if (m.type == "d_inv" || m.type == "d_inverter") {
            if (auto d = lower_gate(GateKind::Not); !d.ok()) return d;
        } else if (m.type == "d_buf" || m.type == "d_buffer") {
            if (auto d = lower_gate(GateKind::Buf); !d.ok()) return d;
        } else if (m.type == "d_dff") {
            if (groups.size() < 5u) {
                return Diagnostic::error(
                    StatusCode::InvalidArgument,
                    "xspice line " + std::to_string(ln) + ": d_dff requires <d> <clk> <q> [qbar] <model>");
            }
            const NetId d_net = get_or_create_net(groups[1].items.front(), engine, out_system, Logic4::L0);
            const NetId clk_net = get_or_create_net(groups[2].items.front(), engine, out_system, Logic4::L0);
            const NetId q_net = get_or_create_net(groups[3].items.front(), engine, out_system, Logic4::L0);
            std::optional<NetId> qb_net;
            if (groups.size() >= 6u && !groups[4].items.empty() && to_lower_copy(groups[4].items.front()) != "null") {
                qb_net = get_or_create_net(groups[4].items.front(), engine, out_system, Logic4::L1);
            }
            const double clk_delay = std::max(0.0, param_or(m, "clk_delay", param_or(m, "delay", 0.0)));
            engine.add_dff(inst_id, clk_net, d_net, q_net, qb_net, clk_delay);
        } else if (m.type == "d_clock" || m.type == "d_osc") {
            const NetId clk_net = get_or_create_net(groups[1].items.front(), engine, out_system, Logic4::L0);
            double period_s = param_or(m, "period", 0.0);
            if (period_s <= 0.0) {
                const double freq = param_or(m, "frequency", param_or(m, "freq", 1.0e6));
                period_s = (freq > 0.0) ? (1.0 / freq) : 1.0e-6;
            }
            const double first_edge = std::max(0.0, param_or(m, "first_edge", 0.0));
            engine.add_clock(inst_id, clk_net, period_s, first_edge, Logic4::L0);
        } else if (m.type == "adc_bridge") {
            if (groups.size() < 4u || groups[1].items.size() != groups[2].items.size() || groups[1].items.empty()) {
                return Diagnostic::error(
                    StatusCode::InvalidArgument,
                    "xspice line " + std::to_string(ln) + ": adc_bridge requires matching analog input and digital output ports");
            }
            const double v_low = param_or(m, "in_low", 0.8);
            const double v_high = param_or(m, "in_high", 2.0);
            const double delay_s = std::max(0.0, param_or(m, "rise_delay", param_or(m, "delay", 0.0)));
            for (std::size_t idx = 0u; idx < groups[1].items.size(); ++idx) {
                const std::string anode_key = to_lower_copy(groups[1].items[idx]);
                const auto nit = analog_node_lookup.find(anode_key);
                if (nit == analog_node_lookup.end()) {
                    return Diagnostic::error(
                        StatusCode::InvalidArgument,
                        "xspice line " + std::to_string(ln) + ": adc_bridge unknown analog node '" + anode_key + "'");
                }
                const NetId dnet = get_or_create_net(groups[2].items[idx], engine, out_system, Logic4::L0);
                A2DConnect conn{};
                conn.id = (groups[1].items.size() == 1u) ? inst_id : (inst_id + "_" + std::to_string(idx));
                conn.analog_p = nit->second;
                conn.analog_n = core::NodeId{0u};
                conn.digital_net = dnet;
                conn.v_low = v_low;
                conn.v_high = v_high;
                conn.delay_s = delay_s;
                out_system.a2d_connects.push_back(std::move(conn));
            }
        } else if (m.type == "dac_bridge") {
            if (groups.size() < 4u || groups[1].items.size() != groups[2].items.size() || groups[1].items.empty()) {
                return Diagnostic::error(
                    StatusCode::InvalidArgument,
                    "xspice line " + std::to_string(ln) + ": dac_bridge requires matching digital input and analog source ports");
            }
            const double v_low = param_or(m, "out_low", 0.0);
            const double v_high = param_or(m, "out_high", 3.3);
            const double v_undef = param_or(m, "out_undef", 0.5 * (v_low + v_high));
            const double t_rise = std::max(1.0e-15, param_or(m, "t_rise", 1.0e-9));
            const double t_fall = std::max(1.0e-15, param_or(m, "t_fall", t_rise));
            for (std::size_t idx = 0u; idx < groups[1].items.size(); ++idx) {
                const std::string din_key = to_lower_copy(groups[1].items[idx]);
                D2AConnect conn{};
                conn.id = (groups[1].items.size() == 1u) ? inst_id : (inst_id + "_" + std::to_string(idx));
                if (const auto wit = out_system.wreals.find(din_key); wit != out_system.wreals.end()) {
                    conn.wreal_net = wit->second;
                } else {
                    conn.digital_net = get_or_create_net(din_key, engine, out_system, Logic4::L0);
                }
                conn.analog_source_id = groups[2].items[idx];
                conn.v_low = v_low;
                conn.v_high = v_high;
                conn.v_x = v_undef;
                conn.t_rise_s = t_rise;
                conn.t_fall_s = t_fall;
                out_system.d2a_connects.push_back(std::move(conn));
            }
        } else {
            return Diagnostic::error(
                StatusCode::Unsupported,
                "xspice line " + std::to_string(ln) + ": unsupported XSPICE code-model type '" + m.type + "'");
        }
    }

    return Diagnostic::success();
}

Diagnostic parse_verilog_rnm_module(
    const std::string& source_text,
    DigitalEngine& engine,
    ParsedMixedSystem& out_system) {
    auto toks = tokenize_verilog(source_text);
    VerilogRnmParser parser(std::move(toks), engine, out_system);
    return parser.parse_module();
}

}  // namespace spice::mixed
