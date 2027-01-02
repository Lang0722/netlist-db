#include "signal/reads.h"

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <type_traits>

#include "elab/circuit_names.h"
#include "text/chars.h"

namespace spice::signal {

namespace {

using std::size_t;
using std::string_view;

// Calls `f(letter, name)` for each name in the `v(...)` and `i(...)` of an expression.
template <class F>
void for_each_probe(string_view text, F f) {
    for (size_t k = 0; k + 1 < text.size(); ++k) {
        const char letter = ascii_lower(text[k]);
        const bool is_word = k > 0 && key_char_len(text.substr(k - 1)) > 0; // (`div(`)
        if ((letter != 'v' && letter != 'i') || text[k + 1] != '(' || is_word) continue;
        const size_t end = std::min(text.find(')', k), text.size());
        string_view names = text.substr(k + 2, end - k - 2);
        while (!names.empty()) {
            const size_t comma = std::min(names.find(','), names.size());
            f(letter, trim(names.substr(0, comma)));
            names.remove_prefix(std::min(comma + 1, names.size()));
        }
        k = end;
    }
}

} // namespace

std::vector<Read> reads_of(const Circuit& circuit, CellId id) {
    const Cell& cell = circuit.cells[id];
    std::vector<Read> reads;
    CircuitNames names(circuit); // (its tables are made when a name is looked up)
    std::uint32_t line = 0;
    const auto add = [&](NodeId node) {
        const bool is_known = std::any_of(reads.rbegin(), reads.rend(), [&](const Read& read) {
            return read.line == line && read.node == node;
        });
        if (node != kNoId && node != kGround && !is_known) reads.push_back(Read{line, node});
    };
    const auto add_source = [&](const Device& source) {
        for (const NodeId node : source.nodes) add(node);
    };
    const auto read_values = [&](const Device& device) {
        for (const Expression& value : device.expressions) {
            for_each_probe(value.text, [&](char letter, string_view name) {
                if (letter == 'v') {
                    add(names.node_in(id, name));
                } else if (const Device* source = names.device_in(id, name)) {
                    add_source(*source);
                }
            });
        }
    };
    for_each_list(cell, [&](const auto& list) {
        using List = std::decay_t<decltype(list)>;
        constexpr bool is_source =
            std::is_same_v<List, std::vector<ControlledSourceDevice>>;
        constexpr bool is_passive = std::is_same_v<List, std::vector<PassiveDevice>>;
        if constexpr (!is_source && !is_passive) {
            line += static_cast<std::uint32_t>(list.size());
        } else {
            for (const auto& device : list) {
                read_values(device);
                if constexpr (is_source) {
                    for (const std::uint32_t source : device.sources) {
                        if (source != kNoId) add_source(cell.voltage_sources[source]);
                    }
                }
                ++line;
            }
        }
    });
    return reads;
}

} // namespace spice::signal
