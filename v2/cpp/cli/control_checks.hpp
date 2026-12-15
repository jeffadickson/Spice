#pragma once

#include "parser/spice_parser.hpp"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

// A bounded result checker, deliberately outside the DAE engine. There is no
// filesystem, shell, model mutation or access to another plot or simulation.
namespace spice::cli {
class ControlChecks {
    using Values = std::unordered_map<std::string, double>;
    struct Instruction {
        std::string op, arg;
        std::size_t end{}, alternative{};
    };
    std::vector<Instruction> code_;
    Values scalars_, signals_;
    parser::ScalarFunctions functions_;
    std::unordered_map<std::string, std::string> strings_;
    std::unordered_map<std::string, std::vector<double>> vectors_;
    std::size_t budget_{20000};
    bool ready_{}, stopped_{};

    static std::string trim(const std::string& s) {
        const auto i = s.find_first_not_of(" \t\r\n");
        return i == s.npos ? "" : s.substr(i, s.find_last_not_of(" \t\r\n") - i + 1);
    }
    static std::string lower(std::string s) {
        for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }
    static std::string name(const std::string& raw) {
        auto s = lower(trim(raw));
        if (s.empty() || s.size() > 128 || std::isdigit(static_cast<unsigned char>(s.front())) ||
            s.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != s.npos)
            throw std::runtime_error("invalid identifier: " + s);
        return s;
    }
    static std::string number(double x) {
        if (!std::isfinite(x)) throw std::runtime_error("nonfinite control value");
        std::ostringstream s;
        s << std::setprecision(17) << x;
        return s.str();
    }
    // Substitute once only. Text values are restricted to node-name characters.
    std::string expand(const std::string& s) const {
        std::string result;
        for (std::size_t i = 0; i < s.size();) {
            if (result.size() > 4096) throw std::runtime_error("expanded line too long");
            bool braced = s.compare(i, 2, "{$") == 0;
            if (braced) ++i;
            if (s[i] != '$') { result += s[i++]; continue; }
            ++i;
            bool numeric = i < s.size() && s[i] == '&';
            if (numeric) ++i;
            const auto begin = i;
            while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_')) ++i;
            auto id = lower(s.substr(begin, i - begin));
            if (numeric && i < s.size() && s[i] == '(' && (id == "v" || id == "i")) {
                auto close = s.find(')', i);
                if (close == s.npos) throw std::runtime_error("missing probe delimiter");
                id = lower(s.substr(begin, close - begin + 1));
                i = close + 1;
                if (ready_ && signals_.contains(id)) result += number(signals_.at(id));
                else if (id.starts_with("v(")) result += number(scalars_.at(id.substr(2, id.size()-3)));
                else throw std::runtime_error("missing probe " + id);
            } else if (numeric) result += number(scalars_.at(id));
            else result += strings_.at(id);
            if (braced && (i == s.size() || s[i++] != '}')) throw std::runtime_error("missing }");
        }
        return result;
    }
    double eval(std::string expr) const {
        expr = lower(expand(expr));
        std::string out;
        for (std::size_t i = 0; i < expr.size();) {
            // Resolve exact plot names before the scalar parser sees numeric node labels.
            if ((i == 0 || (!std::isalnum(static_cast<unsigned char>(expr[i-1])) && expr[i-1] != '_')) &&
                (expr.compare(i, 2, "v(") == 0 || expr.compare(i, 2, "i(") == 0)) {
                auto end = expr.find(')', i);
                if (!ready_ || end == expr.npos) throw std::runtime_error("invalid or premature probe");
                const auto key = expr.substr(i, end - i + 1);
                if (!signals_.contains(key)) throw std::runtime_error("missing probe " + key);
                out += "(" + number(signals_.at(key)) + ")";
                i = end + 1;
            } else {
                if (expr[i] == '=' && (i == 0 || std::string("!<>=").find(expr[i-1]) == expr.npos)
                    && expr[i+1] != '=') out += '=';
                out += expr[i++];
            }
        }
        std::string error;
        double value{};
        if (!parser::evaluate_scalar(out, scalars_, functions_, value, error)) throw std::runtime_error(error);
        return value;
    }
    void assign(const Instruction& cmd) {
        const auto eq = cmd.arg.find('=');
        if (eq == cmd.arg.npos) throw std::runtime_error("expected assignment");
        auto key = name(cmd.arg.substr(0, eq));
        auto rhs = trim(cmd.arg.substr(eq + 1));
        if (cmd.op == "set") {
            if (rhs.size() < 2 || rhs.front() != '"' || rhs.back() != '"')
                throw std::runtime_error("only quoted local names supported");
            strings_[key] = name(expand(rhs.substr(1, rhs.size()-2)));
            return;
        }
        // A ramp is zero-based in Nutmeg. Only a scalar offset is supported.
        const auto v = lower(rhs).find("vector(");
        if (v == rhs.npos) {
            scalars_[key] = eval(rhs);
            vectors_.erase(key);
            return;
        }
        const auto prefix = trim(rhs.substr(0, v));
        if ((!prefix.empty() && prefix.back() != '+') || rhs.back() != ')')
            throw std::runtime_error("unsupported vector expression");
        double base = prefix.empty() ? 0 : eval(prefix.substr(0, prefix.size()-1));
        double count = eval(rhs.substr(v+7, rhs.size()-v-8));
        if (count < 1 || count > 4096 || std::floor(count) != count)
            throw std::runtime_error("invalid vector length");
        auto& values = vectors_[key];
        values.clear();
        for (int i = 0; i < count; ++i) values.push_back(base + i);
        scalars_.erase(key);
    }
    void define(const std::string& arg) {
        const auto left = arg.find('('), right = arg.find(')');
        if (left >= right || right == arg.npos) throw std::runtime_error("bad function signature");
        auto key = name(arg.substr(0, left));
        parser::ScalarFunction fn;
        fn.body = trim(arg.substr(right + 1));
        if (fn.body.empty() || fn.body.size() > 512 || arg[right-1] == ',')
            throw std::runtime_error("invalid function");
        std::istringstream args(arg.substr(left+1, right-left-1));
        for (std::string p; std::getline(args, p, ',');) {
            auto id = name(p);
            if (std::find(fn.params.begin(), fn.params.end(), id) != fn.params.end())
                throw std::runtime_error("duplicate argument");
            fn.params.push_back(id);
        }
        functions_[key] = std::move(fn);
    }
    void execute(std::size_t start, std::size_t stop) {
        for (auto pc = start; pc < stop && !stopped_; ++pc) {
            if (!budget_--) throw std::runtime_error("instruction limit");
            const auto& c = code_[pc];
            if (c.op == "op" || c.op == "ac") ready_ = true;
            else if (c.op == "define") define(c.arg);
            else if (c.op == "let" || c.op == "set") assign(c);
            else if (c.op == "if") {
                if (eval(c.arg) != 0) execute(pc+1, c.alternative ? c.alternative : c.end);
                else if (c.alternative) execute(c.alternative+1, c.end);
                pc = c.end;
            } else if (c.op == "foreach") {
                std::istringstream args(c.arg);
                std::string key, list, extra;
                if (!(args >> key >> list) || !list.starts_with("$&") || args >> extra)
                    throw std::runtime_error("expected foreach variable $&vector");
                const auto snapshot = vectors_.at(name(list.substr(2)));
                for (auto value : snapshot) {
                    if (stopped_) break;
                    if (!budget_--) throw std::runtime_error("iteration limit");
                    strings_[name(key)] = number(value);
                    execute(pc+1, c.end);
                }
                pc = c.end;
            } else if (c.op == "quit") {
                if (!ready_ || (!c.arg.empty() && eval(c.arg) != 0))
                    throw std::runtime_error("control check failed: quit " + c.arg);
                stopped_ = true;
            } else if (c.op == "echo") std::cerr << expand(c.arg) << '\n';
            else if (c.op == "print") std::cerr << c.arg << " = " << number(eval(c.arg)) << '\n';
            else throw std::runtime_error("unexpected command " + c.op);
        }
    }
public:
    // Pair all delimiters before dispatch. The one plot cannot be conditional.
    explicit ControlChecks(const std::vector<std::string>& lines) {
        std::vector<std::size_t> stack;
        int plots = 0;
        for (const auto& raw : lines) {
            auto line = trim(raw);
            if (line.empty() || line.front() == '*') continue;
            if (line.size() > 1024) throw std::runtime_error("control line too long");
            auto p = line.find_first_of(" \t");
            auto op = lower(line.substr(0,p));
            auto arg = p == line.npos ? "" : trim(line.substr(p));
            const auto pc = code_.size();
            if (op == "if" || op == "foreach") {
                if (stack.size() >= 16) throw std::runtime_error("excessive nesting");
                stack.push_back(pc);
            } else if (op == "else" || op == "end") {
                if (stack.empty() || !arg.empty()) throw std::runtime_error("invalid " + op);
                auto& parent = code_[stack.back()];
                if (op == "else") {
                    if (parent.op != "if" || parent.alternative) throw std::runtime_error("invalid else");
                    parent.alternative = pc;
                } else { parent.end = pc; stack.pop_back(); }
            } else if (op == "op" || op == "ac") {
                if (!stack.empty() || ++plots > 1) throw std::runtime_error("expected one unconditional plot");
            } else if (op != "let" && op != "set" && op != "define" && op != "echo" &&
                       op != "print" && op != "quit") throw std::runtime_error("unsupported command " + op);
            code_.push_back({op, arg});
        }
        if (!stack.empty() || plots != 1) throw std::runtime_error("unbalanced program or missing OP/AC");
    }
    void run(Values signals, std::ostream& json) {
        signals_ = std::move(signals);
        signals_["v(0)"] = 0.0;
        execute(0, code_.size());
        json << ",\n  \"control_scalars\": {";
        bool first = true;
        for (const auto& [key,value] : scalars_) {
            if (!first) json << ", ";
            json << '"' << key << "\": " << number(value);
            first = false;
        }
        json << "}";
    }
};
} // namespace spice::cli
