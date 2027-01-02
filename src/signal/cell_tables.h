// What the cells of a circuit are to a signal: the pins on their nodes, the cells that are only
// one device (the subckt that a PDK has around a transistor), and the nodes that are supplies.
// Each cell is read once, so this follows the cells and not the instances.
#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "elab/cell_pins.h"
#include "elab/circuit_names.h"
#include "signal/kinds.h"
#include "signal/reads.h"
#include "signal/wires.h"
#include "spice/circuit.h"
#include "spice/count.h"

namespace spice::signal {

// The pins of the transistors on a net, those of the N type first and then those of the P type.
// They tell a supply from a signal.
struct Uses {
    Count sources[2] = {0, 0};
    Count drains[2] = {0, 0};
    Count gates[2] = {0, 0};
    Count bodies[2] = {0, 0};

    void add(const Uses& other, Count times = 1);
    Count channels(std::size_t type) const { return add_counts(sources[type], drains[type]); }
    Count all_gates() const { return add_counts(gates[0], gates[1]); }
};

// Of one cell. A line of it is a number, as in CellPins. Of the nodes that wires join, the one that
// stands for their net (CellTables::net_of) has what is on all of them.
struct CellTable {
    CellPins pins;
    std::vector<Read> reads;       // what the values of its lines follow with no pin, by line
    std::vector<DeviceKind> kinds; // by line; of a call, that of its cell (`kind`)
    std::vector<char> supplies;    // by node: 'p' for a power supply, 'n' for a ground, else 0
    // Of the ports, here and below, and of the shared nodes: what the lines of the cell have on
    // them
    std::vector<Uses> uses;
    std::vector<bool> has_shared; // by shared node: it has a pin here or below
    // By shared node and type ('n', then 'p'): the channel of a transistor is on it here or below
    std::vector<bool> has_channel[2];
    std::uint32_t devices = 0; // the lines before the calls
    Count transistors = 0;     // here and below; a cell that is a transistor is one
    bool has_unknown = false;  // here or below: a line that a signal cannot be followed through
    // What an instance of it is for the cell above: Does::Cell, or one device whose pins are its
    // ports
    DeviceKind kind;

    // Those of one line: the first one of them, and how many
    const Read* reads_of(std::uint32_t line) const;
    std::size_t read_count(std::uint32_t line) const;
};

class CellTables {
  public:
    // `joined`: by CellId and node the node that stands for its net, as the DSPF of a cell joins
    // them. Empty for a cell, or for all: there is none. `has_meters`: as in find_wires
    explicit CellTables(const Circuit& circuit, const std::vector<std::vector<NodeId>>& joined = {},
                        bool has_meters = true);

    const Circuit& circuit() const { return circuit_; }
    const CellTable& operator[](CellId id) const { return tables_[id]; }
    std::size_t shared() const { return circuit_.shared_nodes.size(); }
    // As `ports_of`. Those of the root are looked up once: that reads all its names.
    std::vector<PortNode> ports(CellId id) const {
        return id == circuit_.root_cell ? root_ports_ : ports_of(circuit_, id);
    }
    // The node that stands for the net of `node` in the cell: itself, when no wire is on it
    NodeId net_of(CellId id, NodeId node) const {
        const std::vector<NodeId>& net_of = wires_[id].net_of;
        return net_of.empty() ? node : net_of[node];
    }
    // The node by which lines of the cell name the net whose home is the node `place` in one of its
    // instances, counted as Cell::inner_nodes; kNoId: none does
    NodeId inner_node(CellId id, FlatNode place) const;
    const Wires& wires(CellId id) const { return wires_[id]; }
    // Whether the line is a resistor of an extraction that only joins nodes of one net. (Another
    // one with both ends on a net is a part of the circuit, as a dummy is.)
    bool is_wire(CellId id, std::uint32_t line) const;
    // Whether the line is one of Wires::capacitors
    bool is_stray(CellId id, std::uint32_t line) const;
    // Calls `f(line, pin)` for what the lines of a cell have on the net that `node` stands for. Of
    // a device `pin` is the place among its nodes, and after them come the nets that its value
    // reads; of an instance of a cell it is the node in there: a port, or `node` itself when that
    // is a shared one.
    template <class F>
    void for_each_pin(CellId id, NodeId node, F f) const;
    // The pins of transistors on the net that `node` stands for, in the cell and below
    Uses uses_of(CellId id, NodeId node) const;
    // The supply type of the net of a node
    char supply(CellId id, NodeId node) const { return tables_[id].supplies[net_of(id, node)]; }

  private:
    void read(CellId id, const std::vector<NodeId>& joined, bool has_meters);
    void join_inner_nodes(CellId id);
    DeviceKind kind_of_cell(const Cell& cell, const CellTable& table) const;
    void find_shared_supplies();
    void find_supplies(CellId id, std::vector<std::vector<char>>& given);
    void guess_rails(CellId id);
    char supply_of(CellId id, NodeId node, std::string_view name) const;
    bool is_rail(CellId id, NodeId node, std::size_t type) const;

    const Circuit& circuit_;
    std::vector<CellTable> tables_;                                      // by CellId
    std::vector<Wires> wires_;                                           // the same
    std::vector<std::vector<std::pair<FlatNode, NodeId>>> inner_places_; // the same
    std::vector<char> shared_supplies_;
    const std::vector<PortNode> root_ports_;
};

template <class F>
void CellTables::for_each_pin(CellId id, NodeId node, F f) const {
    const CellTable& table = tables_[id];
    const Cell& cell = circuit_.cells[id];
    for (const Pin pin : table.pins.on(node)) {
        const bool is_cell = table.kinds[pin.line].does == Does::Cell;
        f(pin.line, is_cell ? static_cast<std::uint32_t>(shared() + pin.place) : pin.place);
    }
    for (const Read& read : table.reads) { // (a cell has few)
        if (read.node != node) continue;
        const auto place = static_cast<std::size_t>(&read - table.reads_of(read.line));
        f(read.line, static_cast<std::uint32_t>(device_at(cell, read.line).nodes.size() + place));
    }
    if (node >= shared()) return;
    for (std::uint32_t line = table.devices; line < table.kinds.size(); ++line) {
        const CellId below = cell.calls[line - table.devices].cell;
        if (table.kinds[line].does == Does::Cell && tables_[below].has_shared[node]) f(line, node);
    }
}

} // namespace spice::signal
