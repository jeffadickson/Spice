#pragma once

#include "parser/spice_parser.hpp"
#include <unordered_set>

namespace spice::parser {

// Inspection reuses normal elaboration. No simulation, provider loading or
// perturbation of random parameter expressions is needed for this report.
struct ModelInventory {
    struct Card {
        std::size_t scenario, line;
        std::string name, type;
        std::vector<std::string> assignments;
        std::unordered_set<std::string> ignored;
    };
    struct Binding {
        std::size_t card;
        std::vector<std::string> ignored;
    };
    std::vector<Card> cards;
    std::vector<std::unordered_map<std::string, Binding>> instances;
    void bind(const std::string& id, std::size_t index) {
        instances.back().insert_or_assign(id, Binding{index, {}});
    }
};

// Also returns a structured report when elaboration fails. Its diagnostic
// identifies the first rejection. Never expose a partial circuit as valid.
[[nodiscard]] core::Diagnostic inspect_models(const std::string& text, const ParseOptions& opts,
                                             std::string& json);
[[nodiscard]] core::Diagnostic elaborate_with_inventory(const std::string& text, ParsedDeck& deck,
                                                        const ParseOptions& opts, ModelInventory* audit);
}  // namespace spice::parser
