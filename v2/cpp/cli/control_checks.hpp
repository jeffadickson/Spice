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
    using Columns = std::unordered_map<std::string, std::vector<double>>;
    Values scalars_, signals_, parameters_;
    Columns columns_;
    std::vector<std::size_t> plots_;
    std::size_t remaining_{1000000}; // Bound aggregate expression work across iterations.
    parser::ScalarFunctions functions_;
    std::unordered_map<std::string, std::string> strings_;
    std::unordered_map<std::string, std::vector<double>> vectors_;
    std::size_t budget_{20000};
    bool ready_{}, stopped_{}, fixed_parameters_{};

    static std::string trim(const std::string& s) {
        const auto i = s.find_first_not_of(" \t\r\n");
        return i == s.npos ? "" : s.substr(i, s.find_last_not_of(" \t\r\n") - i + 1);
    }
    static std::string lower(std::string s) {
        for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }
    static std::string name(const std::string& raw, bool node = false) {
        auto s = lower(trim(raw));
        if (s.empty() || s.size() > 128 || std::isdigit(static_cast<unsigned char>(s.front())) ||
            s.find_first_not_of(node ? "abcdefghijklmnopqrstuvwxyz0123456789_." : "abcdefghijklmnopqrstuvwxyz0123456789_") != s.npos)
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
    std::string expand(const std::string& s, bool display = false) const {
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
            } else if (numeric && display && vectors_.contains(id)) {
                for (double value : vectors_.at(id)) {
                    result += " " + number(value);
                    if (result.size() > 4096) throw std::runtime_error("expanded line too long");
                }
            } else if (numeric) result += number(scalars_.at(id));
            else result += strings_.at(id);
            if (braced && (i == s.size() || s[i++] != '}')) throw std::runtime_error("missing }");
        }
        return result;
    }
    // Bind plot columns and named vectors by index. Only scalars broadcast.
    // The existing parameter evaluator owns arithmetic and function semantics.
    std::vector<double> evaluate(std::string expr, unsigned depth = 0) {
        if (depth > 16) throw std::runtime_error("nested reduction limit");
        if (!depth) expr = lower(trim(expand(expr)));
        std::vector<const std::vector<double>*> inputs;
        std::string out;
        auto bind = [&](const std::vector<double>& values) {
            if (values.empty() || (!inputs.empty() && inputs.front()->size() != values.size()))
                throw std::runtime_error("incompatible vector lengths");
            out += "__column" + std::to_string(inputs.size());
            inputs.push_back(&values);
        };
        for (std::size_t i = 0; i < expr.size();) {
            const auto c = static_cast<unsigned char>(expr[i]);
            if (expr[i] == '@' || expr[i] == '"') {
                const auto j = expr.find(expr[i] == '@' ? ']' : '"', i+1);
                if (j == expr.npos) throw std::runtime_error("invalid parameter or axis");
                const auto key = expr.substr(i, j-i+1);
                if (key.front() == '@') {
                    if (!fixed_parameters_) throw std::runtime_error("parameter requires fixed elaboration");
                    if (!ready_ || !parameters_.contains(key)) throw std::runtime_error("unknown parameter " + key);
                    out += "(" + number(parameters_.at(key)) + ")";
                } else bind(columns_.at(key.substr(1,key.size()-2)));
                i = j+1;
            } else if (std::isalpha(c) || c == '_') {
                auto j = i+1;
                while (j < expr.size() && (std::isalnum(static_cast<unsigned char>(expr[j])) || expr[j]=='_')) ++j;
                const auto id = expr.substr(i,j-i);
                if (expr.compare(j, 7, "#branch") == 0) {
                    // ngspice's branch vector uses the same positive-terminal sign as i(source).
                    const auto key = "i(" + id + ")";
                    if (!ready_ || !columns_.contains(key)) throw std::runtime_error("unknown branch " + id);
                    bind(columns_.at(key));
                    j += 7;
                } else if ((id == "vecmax" || id == "vecmin") && expr[j] == '(') {
                    // Reduce only the parenthesized operand, so comparisons
                    // outside it see one scalar independent of vector length.
                    const auto begin = ++j;
                    unsigned level = 1;
                    for (; j < expr.size() && level; ++j) {
                        if (expr[j] == '(') ++level;
                        if (expr[j] == ')') --level;
                    }
                    if (level) throw std::runtime_error("unclosed reduction");
                    const auto values = evaluate(expr.substr(begin, j-begin-1), depth+1);
                    const auto ends = std::minmax_element(values.begin(), values.end());
                    out += "(" + number(id == "vecmax" ? *ends.second : *ends.first) + ")";
                } else if ((id == "v" || id == "i") && expr[j] == '(') {
                    j = expr.find(')',j);
                    if (!ready_ || j == expr.npos) throw std::runtime_error("invalid or premature probe");
                    ++j;
                    const auto key = expr.substr(i,j-i);
                    if (key == "v(0)") out += "0";
                    else if (!columns_.contains(key)) throw std::runtime_error("missing probe " + key);
                    else bind(columns_.at(key));
                } else if (id == "ne") out += "!=";
                else if (id == "eq") out += "==";
                else if (id == "or") out += "||";
                else if (id == "and") out += "&&";
                else if (id.starts_with("__column")) throw std::runtime_error("reserved identifier");
                else if (vectors_.contains(id)) bind(vectors_.at(id));
                else out += id;
                i = j;
            } else {
                if (expr[i] == '=' && (i == 0 || std::string("!<>=").find(expr[i-1]) == expr.npos)
                    && expr[i+1] != '=') out += '=';
                out += expr[i++];
            }
        }
        const auto count = inputs.empty() ? 1u : inputs.front()->size();
        if (count > remaining_) throw std::runtime_error("control sample limit");
        remaining_ -= count;
        Values bindings = scalars_;
        std::vector<double> result(count);
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t k = 0; k < inputs.size(); ++k)
                bindings["__column" + std::to_string(k)] = inputs[k]->at(i);
            std::string error;
            if (!parser::evaluate_scalar(out, bindings, functions_, result[i], error))
                throw std::runtime_error(error);
        }
        return result;
    }
    double eval(const std::string& expr) {
        auto result = evaluate(expr);
        if (result.size() != 1) throw std::runtime_error("expected scalar or explicit reduction");
        return result.front();
    }
    void compose(const std::string& arg) {
        std::istringstream args(arg);
        std::string key, mode, item;
        if (!(args >> key >> mode) || lower(mode) != "values") throw std::runtime_error("expected compose values");
        key = name(key);
        std::vector<double> values;
        while (args >> item) values.push_back(eval(item));
        if (values.empty()) throw std::runtime_error("empty composition");
        vectors_[key] = std::move(values);
        scalars_.erase(key);
    }
    void assign(const Instruction& cmd) {
        const auto eq = cmd.arg.find('=');
        if (eq == cmd.arg.npos) throw std::runtime_error("expected assignment");
        auto key = name(cmd.arg.substr(0, eq));
        auto rhs = trim(cmd.arg.substr(eq + 1));
        if (cmd.op == "set") {
            if (rhs.size() < 2 || rhs.front() != '"' || rhs.back() != '"')
                throw std::runtime_error("only quoted local names supported");
            strings_[key] = name(expand(rhs.substr(1, rhs.size()-2)), true);
            return;
        }
        // A ramp is zero-based in Nutmeg. Only a scalar offset is supported.
        const auto v = lower(rhs).find("vector(");
        if (v == rhs.npos) {
            auto values = evaluate(rhs);
            if (values.size() == 1) {
                scalars_[key] = values.front();
                vectors_.erase(key);
            } else {
                vectors_[key] = std::move(values);
                scalars_.erase(key);
            }
            return;
        }
        const auto prefix = trim(rhs.substr(0, v));
        if ((!prefix.empty() && prefix.back() != '+') || rhs.back() != ')')
            throw std::runtime_error("unsupported vector expression");
        double base = prefix.empty() ? 0 : eval(prefix.substr(0, prefix.size()-1));
        double count = eval(rhs.substr(v+7, rhs.size()-v-8));
        if (count < 1 || count > 4096 || std::floor(count) != count)
            throw std::runtime_error("invalid vector length");
        if (count > remaining_) throw std::runtime_error("control sample limit");
        remaining_ -= static_cast<std::size_t>(count);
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
            if (c.op == "compose") compose(c.arg);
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
            } else if (c.op == "echo") std::cerr << expand(c.arg, true) << '\n';
            else if (c.op == "print") {
                // Keep redirected output in the captured report. The deck must
                // never get filesystem access. Only a bare filename is accepted.
                auto display = c.arg;
                if (const auto pos = display.find(" > "); pos != display.npos) {
                    const auto file = trim(display.substr(pos + 3));
                    if (file.empty() || file.front() == '.' ||
                        file.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-") != file.npos)
                        throw std::runtime_error("invalid print destination");
                    display = trim(display.substr(0, pos));
                    std::cerr << "[captured " << file << "] ";
                }
                std::cerr << display << " = " << number(eval(display)) << '\n';
            }
            else throw std::runtime_error("unexpected command " + c.op);
        }
    }
public:
    // Separate the unconditional analysis schedule from its ordered assertions.
    ControlChecks(const std::vector<std::string>& lines, std::size_t count, Values parameters)
        : parameters_(std::move(parameters)) {
        std::vector<std::size_t> stack;
        if (count == 0 || count > 64) throw std::runtime_error("invalid control plot count");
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
            } else if (op == "op" || op == "ac" || op == "dc") {
                if (!stack.empty()) throw std::runtime_error("conditional analysis");
                plots_.push_back(pc);
            } else if (op != "compose" && op != "let" && op != "set" && op != "define" && op != "echo" &&
                       op != "print" && op != "quit") throw std::runtime_error("unsupported command " + op);
            code_.push_back({op, arg});
        }
        if (!stack.empty() || plots_.size() != count) throw std::runtime_error("unbalanced program or mixed plots");
    }
    // A plot is consumed before the next solve. Named values survive, raw
    // probes are rebound. A premature quit may not silently drop a request.
    void consume(std::size_t index, Columns columns, bool fixed_parameters) {
        fixed_parameters_ = fixed_parameters;
        if (!index) execute(0, plots_.front());
        columns_ = std::move(columns);
        signals_.clear();
        signals_["v(0)"] = 0;
        for (const auto& [id, values] : columns_)
            if (values.size() == 1) signals_[id] = values.front();
        ready_ = true;
        const bool last = index + 1 == plots_.size();
        execute(plots_.at(index)+1, last ? code_.size() : plots_.at(index+1));
        if (stopped_ && !last) throw std::runtime_error("quit before final analysis");
    }
    void publish(std::ostream& json) const {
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
