// The nodes of a cell that are one net to a signal: those that a DSPF gives one net, and those that
// only a wire joins. A wire is
//   - a source of 0 V, which measures a current;
//   - a resistor of an extraction: in a cell with at least 8 resistors that name no model, most of
//     them with a value of their own, each one of less than 1 kOhm.
// The capacitors of that cell which name no model are those of the wires. So they are where there
// are no such resistors, but at least 8 capacitors, most with a value of their own of more than
// three digits: an engineer draws round values, or equal ones. Some extractions have a cell for
// each net, with nothing else in it. There, and in the cells that call it, one such resistor or
// capacitor is enough.
// A node does not become a supply by a wire when a gate is on it, or a transistor of the other type
// (the load of an amplifier). Two ports never become one: what joins them is a wire of the cells
// above.
#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "signal/kinds.h"
#include "spice/circuit.h"

namespace spice::signal {

// What is on a node, here and below, by one bit each
enum Trait : std::uint8_t {
    kHasGate = 1,
    kHasN = 2, // the drain or the source of an N transistor
    kHasP = 4,
    kHasSource = 8, // what gives it a voltage or a current
    kHasOther = 16, // a line that a signal cannot be followed through
};

struct Wires {
    // By node: the one that stands for its net. Empty: each node is a net of its own.
    std::vector<NodeId> net_of;
    // The ports and the shared nodes that wires join
    std::vector<std::pair<NodeId, NodeId>> outside;
    std::vector<std::uint8_t> traits; // of the shared nodes and the ports
    std::size_t resistors = 0;        // that are wires
    std::size_t capacitors = 0;       // of wires: then all those that name no model
    bool has_pieces = false; // of an extraction: its nodes are pieces of nets, and not nets
    bool is_net = false;     // the cell has nothing but the wires of a net
};

// Of the cell `id`. `kinds`: of its lines, in the order of CellPins. `known`: the wires of the
// cells before it, by CellId; it calls no other. `given`: by node the one that stands for its net,
// from a DSPF; empty for none. `has_meters`: a source of 0 V is a wire, as it is for a signal. Else
// it is a device between two nets, as it is written.
Wires find_wires(const Circuit& circuit, CellId id, const std::vector<DeviceKind>& kinds,
                 const std::vector<Wires>& known, const std::vector<NodeId>& given,
                 bool has_meters = true);

// Whether a source of 0 V is anywhere in the circuit
bool has_zero_source(const Circuit& circuit);
// Whether the device can be a wire of an extraction: a resistor of less than 1 kOhm that names no
// model
bool can_be_wire(const Device& device);

} // namespace spice::signal
