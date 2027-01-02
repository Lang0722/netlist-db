#include "spice/circuit_index.h"

#include <algorithm>
#include <cstdint>
#include <vector>

#include "elab/cell_pins.h"
#include "elab/circuit_names.h"

namespace spice {

using std::string_view;

namespace {

using PinVisitor = std::function<void(const Instance&, const Device&, std::size_t)>;

} // namespace

struct CircuitIndex::Tables {
    explicit Tables(const Circuit& circuit);

    // Those on the node `node` of the cell of `at`, in `at` and in the instances below
    void visit_pins(const Instance& at, NodeId node, const PinVisitor& f) const;
    Instance instance_at(const Way& way) const;

    const Circuit& circuit;
    const CellId root;
    CircuitNames names;         // (it does not change after the tables are made)
    std::vector<CellPins> pins; // of each cell
};

CircuitIndex::Tables::Tables(const Circuit& circuit)
    : circuit(circuit), root(circuit.root_cell), names(circuit) {
    pins.reserve(circuit.cells.size());
    // (The cells that a cell calls come before it.)
    const auto leads = [this](CellId below, NodeId port) { return pins[below].has(port); };
    for (CellId id = 0; id < circuit.cells.size(); ++id) {
        names.make_tables(id);
        pins.emplace_back(circuit, circuit.cells[id], leads);
    }
}

void CircuitIndex::Tables::visit_pins(const Instance& at, NodeId node, const PinVisitor& f) const {
    const Cell& cell = *at.cell;
    const CellPins& own = pins[static_cast<std::size_t>(at.cell - circuit.cells.data())];
    const std::size_t devices = device_count(cell);
    for (const Pin pin : own.on(node)) {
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
    Way way;
    NodeId node = kNoId;
    if (!in.names.find_node(in.root, name, way, node)) return false;
    found = in.circuit.node(in.instance_at(way), node);
    return true;
}

bool CircuitIndex::find_instance(string_view path, Instance& found) const {
    Tables& in = *tables_;
    Way way;
    if (!in.names.find_instance(in.root, path, way)) return false;
    found = in.instance_at(way);
    return true;
}

const Device* CircuitIndex::find_device(string_view name, Instance& at) const {
    Tables& in = *tables_;
    Way way;
    const Device* found = in.names.find_device(in.root, name, way);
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
