// The pins on each node of a cell, in one table: a CircuitIndex and the trace of a signal look them
// up. It takes 8 bytes for each pin and 4 for each node.
#pragma once

#include <cstddef>
#include <cstdint>
#include <numeric>
#include <vector>

#include "elab/circuit_names.h"
#include "spice/circuit.h"

namespace spice {

// A place of a line of a cell where a node is: `line` is the number of a device (`device_at`),
// or that of a call, counted on from the last device
struct Pin {
    std::uint32_t line = 0;
    std::uint32_t place = 0;
};

// How many nodes a line of `cell` can name, with the shared ones
inline std::size_t node_count(const Circuit& circuit, const Cell& cell) {
    return circuit.shared_nodes.size() + cell.ports + cell.nodes.size() + cell.inner_nodes.size();
}

class CellPins {
  public:
    struct Range {
        const Pin* first = nullptr;
        const Pin* last = nullptr;
        const Pin* begin() const { return first; }
        const Pin* end() const { return last; }
        std::size_t size() const { return static_cast<std::size_t>(last - first); }
    };

    CellPins() = default;
    // Of a call, the table has only the pins where `leads(cell, port)`: that port (a NodeId) of
    // the cell that is called leads to a device.
    template <class Leads>
    CellPins(const Circuit& circuit, const Cell& cell, Leads leads)
        : CellPins(circuit, cell, leads, [](NodeId node) { return node; }) {}
    // A pin on `node` counts as one on `net_of(node)`.
    template <class Leads, class NetOf>
    CellPins(const Circuit& circuit, const Cell& cell, Leads leads, NetOf net_of);

    bool has(NodeId node) const { return first_[node] < first_[node + 1]; }
    Range on(NodeId node) const {
        return Range{pins_.data() + first_[node], pins_.data() + first_[node + 1]};
    }

  private:
    std::vector<Pin> pins_;
    // Where the pins of a node start, for each NodeId of the cell and the one after them
    std::vector<std::uint32_t> first_;
};

template <class Leads, class NetOf>
CellPins::CellPins(const Circuit& circuit, const Cell& cell, Leads leads, NetOf net_of) {
    const auto for_each_pin = [&](auto f) {
        std::uint32_t line = 0;
        for_each_list(cell, [&](const auto& list) {
            for (const Device& device : list) {
                for (std::uint32_t k = 0; k < device.nodes.size(); ++k) {
                    f(net_of(device.nodes[k]), Pin{line, k});
                }
                ++line;
            }
        });
        for (const Call& call : cell.calls) {
            for (std::uint32_t k = 0; k < call.nodes.size(); ++k) {
                const auto port = static_cast<NodeId>(circuit.shared_nodes.size() + k);
                if (leads(call.cell, port)) f(net_of(call.nodes[k]), Pin{line, k});
            }
            ++line;
        }
    };
    // The numbers of the pins, two places on: their sums are in `first_[node + 1]` where those of
    // `node` start, and go to where they end as the pins come in.
    first_.resize(node_count(circuit, cell) + 2);
    for_each_pin([&](NodeId node, Pin) { ++first_[node + 2]; });
    std::partial_sum(first_.begin(), first_.end(), first_.begin());
    pins_.resize(first_.back());
    for_each_pin([&](NodeId node, Pin pin) { pins_[first_[node + 1]++] = pin; });
    first_.pop_back();
}

} // namespace spice
