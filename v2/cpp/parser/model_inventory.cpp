#include "parser/model_inventory.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include <type_traits>

namespace spice::parser {
namespace {
// Escape every JSON control byte, including embedded tabs in model expressions.
std::string quote(std::string_view value) {
    constexpr char hex[] = "0123456789abcdef";
    std::string s{"\""};
    for (unsigned char c : value) {
        if (c < 32) {
            s += "\\u00";
            s += hex[c >> 4];
            s += hex[c & 15];
        } else {
            if (c == '"' || c == '\\') s += '\\';
            s += static_cast<char>(c);
        }
    }
    return s + '"';
}

void scalar(std::ostream& out, double x) {
    if (!std::isfinite(x)) throw std::domain_error("Nonfinite model inventory field");
    out << x;
}
void scalar(std::ostream& out, int x) { out << x; }
void scalar(std::ostream& out, bool x) { out << (x ? "true" : "false"); }
void scalar(std::ostream& out, std::optional<double> x) {
    if (x) scalar(out, *x);
    else out << "null";
}
void scalar(std::ostream& out, std::complex<double> x) {
    out << '[';
    scalar(out, x.real());
    out << ',';
    scalar(out, x.imag());
    out << ']';
}

template<class T>
void element(std::ostream& out, const T& device) {
    std::string_view kind;
    out << "{\"id\":" << quote(device.id) << ",\"effective\":{";
    bool first = true;
    [[maybe_unused]] const auto field = [&](const char* name, auto value) {
        if (!first) out << ',';
        first = false;
        out << quote(name) << ':';
        scalar(out, value);
    };
#include "parser/inventory_fields.inc"
    out << "},\"kind\":" << quote(kind);
    if constexpr (std::is_same_v<T, core::OsdiInstanceSpec>) {
        out << ",\"provider\":\"osdi-unloaded\",\"module\":" << quote(device.model_name)
            << ",\"library\":" << quote(device.library_path) << ",\"overrides\":[";
        for (const auto& [name, value] : device.instance_params) {
            if (!first) out << ',';
            first = false;
            out << '[' << quote(name) << ',';
            scalar(out, value);
            out << ']';
        }
        out << ']';
    } else {
        out << ",\"provider\":\"native-v2\"";
    }
    if constexpr (std::is_same_v<T, core::MosfetSpec>) {
        if (device.level == 49 || device.level == 54) {
            const char* charge = device.capmod > 0 ? "unsupported" :
                device.xpart < 0 ? "intrinsic-disabled" :
                device.capmod == 0 ? "capmod-0" : "approximation";
            out << ",\"profile\":\"reduced-bsim" << (device.level == 49 ? '3' : '4')
                << "\",\"dc\":\"reduced\",\"ac_transient_charge\":" << quote(charge);
        }
    }
    out << '}';
}

// Bindings include the original identifiers of expanded models such as URC.
// The final scalar IR lives separately so generated elements are never lost.
void scenario(std::ostream& out, const core::Circuit& circuit,
              const std::unordered_map<std::string, ModelInventory::Binding>& bindings) {
    std::vector<std::string> ids;
    for (const auto& item : bindings) ids.push_back(item.first);
    std::sort(ids.begin(), ids.end());
    out << "{\"name\":" << quote(circuit.name) << ",\"bindings\":[";
    for (const auto& id : ids) {
        const auto& b = bindings.at(id);
        if (&id != &ids.front()) out << ',';
        out << "{\"id\":" << quote(id) << ",\"card\":" << b.card << ",\"ignored_instance_fields\":[";
        for (const auto& token : b.ignored) {
            if (&token != &b.ignored.front()) out << ',';
            out << quote(token);
        }
        out << "]}";
    }
    out << "],\"elements\":[";
    for (const auto& spec : circuit.elements) {
        if (&spec != &circuit.elements.front()) out << ',';
        std::visit([&](const auto& dev) { element(out, dev); }, spec);
    }
    out << "]}";
}
}  // namespace

core::Diagnostic inspect_models(const std::string& text, const ParseOptions& opts, std::string& json) {
    ModelInventory audit;
    ParsedDeck deck;
    const auto result = elaborate_with_inventory(text, deck, opts, &audit);
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(17) << "{\"schema\":\"spice.models/1\",\"elaborated\":"
        << (result.ok() ? "true" : "false") << ",\"diagnostic\":" << quote(result.message)
        << ",\"cards\":[";
    for (const auto& c : audit.cards) {
        if (&c != &audit.cards.front()) out << ',';
        out << "{\"name\":" << quote(c.name) << ",\"type\":" << quote(c.type)
            << ",\"scenario\":" << c.scenario << ",\"line\":" << c.line << ",\"parameters\":[";
        for (const auto& token : c.assignments) {
            if (&token != &c.assignments.front()) out << ',';
            auto key = token.substr(0, token.find('='));
            for (auto& ch : key) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            const char* status = c.ignored.contains(key) ? (key == "version" ? "metadata" : "ignored")
                : result.ok() ? "parsed" : "unconfirmed";
            out << "{\"name\":" << quote(key) << ",\"token\":" << quote(token)
                << ",\"disposition\":" << quote(status) << '}';
        }
        out << "]}";
    }
    out << "],\"scenarios\":[";
    if (result.ok()) {
        scenario(out, deck.circuit, audit.instances.at(0));
        for (std::size_t i = 0; i < deck.alter_decks.size(); ++i) {
            out << ',';
            scenario(out, deck.alter_decks[i].circuit, audit.instances.at(i + 1));
        }
    }
    out << "]}";
    json = out.str();
    return result;
}
}  // namespace spice::parser
