#include "spice/circuit_index.h"

#include <algorithm>
#include <cstdint>
#include <numeric>
#include <utility>
#include <vector>

#include "elab/circuit_names.h"
#include "text/name_table.h"

namespace spice {

using std::string_view;

namespace {

using PinVisitor = std::function<void(const Instance&, const Device&, std::size_t)>;

// A place of a line of a cell where a node is: `line` is the number of a device (`device_at`),
// or that of a call, counted on from the last device
struct Pin {
    std::uint32_t line = 0;
    std::uint32_t place = 0;
};

// The pins of a cell, by the node. Of a call, only the ports that lead to a device.
struct CellPins {
    std::vector<Pin> pins;
    // Where the pins of a node start, for each NodeId of the cell and the one after them
    std::vector<std::uint32_t> first;

    bool has(NodeId node) const { return first[node] < first[node + 1]; }
};

} // namespace

struct CircuitIndex::Tables {
    explicit Tables(const Circuit& circuit);

    void add_pins(const Cell& cell);
    // Those on the node `node` of the cell of `at`, in `at` and in the instances below
    void visit_pins(const Instance& at, NodeId node, const PinVisitor& f) const;
    Instance instance_at(const Way& way) const;

    const Circuit& circuit;
    const CellId root;
    CircuitNames names; // (it does not change after the tables are made)
    NameTable shared_nodes;
    std::vector<CellPins> pins; // of each cell
};

namespace {

auto shared_names(const Circuit& circuit) {
    return [&circuit](std::size_t k) { return circuit.shared_nodes[k]; };
}

} // namespace

CircuitIndex::Tables::Tables(const Circuit& circuit)
    : circuit(circuit), root(static_cast<CellId>(circuit.cells.size() - 1)), names(circuit),
      shared_nodes(circuit.shared_nodes.size(), shared_names(circuit)) {
    pins.reserve(circuit.cells.size());
    for (CellId id = 0; id < circuit.cells.size(); ++id) {
        names.make_tables(id);
        add_pins(circuit.cells[id]);
    }
}

// (The cells that `cell` calls come before it.)
void CircuitIndex::Tables::add_pins(const Cell& cell) {
    const std::size_t shared = circuit.shared_nodes.size();
    const auto for_each_pin = [&](auto f) {
        std::uint32_t line = 0;
        for_each_list(cell, [&](const auto& list) {
            for (const Device& device : list) {
                for (std::uint32_t k = 0; k < device.nodes.size(); ++k) {
                    f(device.nodes[k], Pin{line, k});
                }
                ++line;
            }
        });
        for (const Call& call : cell.calls) {
            for (std::uint32_t k = 0; k < call.nodes.size(); ++k) {
                const auto port = static_cast<NodeId>(shared + k);
                if (pins[call.cell].has(port)) f(call.nodes[k], Pin{line, k});
            }
            ++line;
        }
    };
    const std::size_t nodes = shared + cell.ports + cell.nodes.size() + cell.inner_nodes.size();
    CellPins made;
    // The numbers of the pins, two places on: their sums are in `first[node + 1]` where those of
    // `node` start, and go to where they end as the pins come in.
    std::vector<std::uint32_t>& first = made.first;
    first.resize(nodes + 2);
    for_each_pin([&](NodeId node, Pin) { ++first[node + 2]; });
    std::partial_sum(first.begin(), first.end(), first.begin());
    made.pins.resize(first.back());
    for_each_pin([&](NodeId node, Pin pin) { made.pins[first[node + 1]++] = pin; });
    first.pop_back();
    pins.push_back(std::move(made));
}

void CircuitIndex::Tables::visit_pins(const Instance& at, NodeId node, const PinVisitor& f) const {
    const Cell& cell = *at.cell;
    const CellPins& own = pins[static_cast<std::size_t>(at.cell - circuit.cells.data())];
    const std::size_t devices = device_count(cell);
    for (std::uint32_t k = own.first[node]; k < own.first[node + 1]; ++k) {
        const Pin pin = own.pins[k];
        if (pin.line < devices) {
            f(at, device_at(cell, pin.line), pin.place);
        } else {
            const auto port = static_cast<NodeId>(circuit.shared_nodes.size() + pin.place);
            visit_pins(circuit.child(at, cell.calls[pin.line - devices]), port, f);
        }
    }
}

Instance CircuitIndex::Tables::instance_at(const Way& way) const {
    Instance at = circuit.root();
    for (const Call* call : way) at = circuit.child(at, *call);
    return at;
}

// ------------------------------------------------------------------- index

CircuitIndex::CircuitIndex(const Circuit& circuit) : tables_(std::make_unique<Tables>(circuit)) {}

CircuitIndex::~CircuitIndex() = default;

bool CircuitIndex::find_node(string_view name, FlatNode& found) const {
    Tables& in = *tables_;
    const Cell& root = in.circuit.cells.back();
    const std::uint32_t shared =
        in.shared_nodes.find(is_ground_name(name) ? "0" : name, shared_names(in.circuit));
    NodeId node = shared != NameTable::kNone ? shared : in.names.node_in(in.root, name);
    Way way;
    if (node == kNoId && !in.names.find_node(root, in.names.calls(in.root), name, way, node)) {
        return false;
    }
    found = in.circuit.node(in.instance_at(way), node);
    return true;
}

bool CircuitIndex::find_instance(string_view path, Instance& found) const {
    Tables& in = *tables_;
    const Cell& root = in.circuit.cells.back();
    Way way;
    if (!path.empty() && !in.names.find_instance(root, in.names.calls(in.root), path, way)) {
        return false;
    }
    found = in.instance_at(way);
    return true;
}

const Device* CircuitIndex::find_device(string_view name, Instance& at) const {
    Tables& in = *tables_;
    const Cell& root = in.circuit.cells.back();
    Way way;
    const Device* found = in.names.device_in(in.root, name);
    if (found == nullptr) {
        found = in.names.find_device(root, in.names.calls(in.root), name, way);
    }
    if (found != nullptr) at = in.instance_at(way);
    return found;
}

void CircuitIndex::for_each_pin(FlatNode node, const PinVisitor& f) const {
    const Tables& in = *tables_;
    const std::size_t shared = in.circuit.shared_nodes.size();
    if (node < shared) {
        // One net at every level: each instance can have pins on it
        const auto id = static_cast<NodeId>(node);
        std::vector<bool> has_one;
        for (const CellPins& pins : in.pins) has_one.push_back(pins.has(id));
        in.circuit.for_each_instance(has_one,
                                     [&](const Instance& at) { in.visit_pins(at, id, f); });
        return;
    }
    // Down to the instance that owns the node. The lines of one above can name it too.
    Instance at = in.circuit.root();
    for (;;) {
        const Cell& cell = *at.cell;
        const FlatNode place = node - at.first_node;
        const std::size_t first = shared + cell.ports;
        if (place < cell.nodes.size()) {
            in.visit_pins(at, static_cast<NodeId>(first + place), f);
            return;
        }
        const std::vector<FlatNode>& inner = cell.inner_nodes;
        const auto named = std::lower_bound(inner.begin(), inner.end(), place);
        if (named != inner.end() && *named == place) {
            const auto k = static_cast<std::size_t>(named - inner.begin());
            in.visit_pins(at, static_cast<NodeId>(first + cell.nodes.size() + k), f);
        }
        at = in.circuit.child(at, cell.call_with(place, &Call::first_node));
    }
}

} // namespace spice
