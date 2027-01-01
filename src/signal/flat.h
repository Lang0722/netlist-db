// A flat circuit whose instances and nets are made when somebody asks for them: a trace goes
// through few of those of a chip. It starts at the root of the circuit, or at a cell, and then the
// ports of the cell lead outside.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "signal/cell_tables.h"
#include "spice/circuit.h"
#include "text/flat_map.h"

namespace spice::signal {

using Place = std::uint32_t; // an instance of a Flat; 0 is the one where it starts
using Net = std::uint32_t;   // a net of a Flat

// A pin of the flat circuit: a line of an instance, and of a device the place among its nodes (after
// them come the nets that its value reads, CellTable::reads), of another cell the node in it: a
// port, or a shared node
struct PinAt {
    Place place = 0;
    std::uint32_t line = 0;
    std::uint32_t pin = 0;

    bool operator==(const PinAt& other) const {
        return place == other.place && line == other.line && pin == other.pin;
    }
};

class Flat {
  public:
    Flat(const CellTables& tables, CellId top);

    const CellTables& tables() const { return tables_; }

    CellId cell_id(Place at) const { return places_[at].cell; }
    const Cell& cell(Place at) const { return tables_.circuit().cells[cell_id(at)]; }
    const CellTable& table(Place at) const { return tables_[cell_id(at)]; }
    // The instance that a call makes, by the number of the call
    Place child(Place above, std::uint32_t call);
    Place above(Place at) const { return places_[at].above; } // (that of the first one: itself)
    std::uint32_t call(Place at) const { return places_[at].call; } // its number in the one above
    std::uint32_t call_number(Place at, const Call& call) const {
        return static_cast<std::uint32_t>(&call - cell(at).calls.data());
    }
    std::string path(Place at) const; // `X1.X2`; empty for the first one

    // The net of a node that a line of an instance names. A net has its home where its name is:
    // that of a port is above, where the calls lead. Nodes that wires join are one net.
    Net net(Place at, NodeId node);
    Net net_at(const PinAt& pin);
    Place home(Net net) const { return nets_[net].home; }
    NodeId node(Net net) const { return nets_[net].node; } // in the cell of its home
    std::string name(Net net) const;                       // `X1.X2.n`
    // An order that does not follow that of the lines: an extraction writes them in any order, and
    // what is alike is to come out alike. By the instance, then by the name in it
    bool is_before(Net a, Net b) const;
    bool is_before(const PinAt& a, const PinAt& b) const; // by the line and the pin of it
    // 'p' for a power supply, 'n' for a ground, 0 for a signal
    char supply(Net net) const { return tables_.supply(cell_id(home(net)), node(net)); }
    // What is outside can drive it, and nobody knows what: a port of the cell or of the subckt
    // where this starts
    bool leads_outside(Net net) const;

    // Calls `f(place, node)` for the home of a net, then for the instances above whose lines name
    // it there (`V1 Xb.vreg 0 1`).
    template <class F>
    void for_each_level(Net net, F f) const;
    // Whether a line above names a node in the instance that the call makes
    bool is_named_inside(Place above, std::uint32_t call) const;

  private:
    struct Instance {
        CellId cell = 0;
        Place above = 0;
        std::uint32_t call = 0;
    };
    struct NetHome {
        Place home = 0;
        NodeId node = 0;
    };

    static std::uint64_t key(std::uint32_t a, std::uint32_t b) {
        return std::uint64_t{a} << 32 | b;
    }
    // The NodeId of an inner node of `cell`, or kNoId
    NodeId inner_node(const Cell& cell, FlatNode place) const;

    const CellTables& tables_;
    bool has_inner_ = false; // a cell has lines that name nodes in its instances
    std::vector<bool> outer_; // the nodes of the first instance that lead outside
    std::vector<Instance> places_;
    std::vector<NetHome> nets_;
    FlatMap children_;
    FlatMap net_of_;
};

template <class F>
void Flat::for_each_level(Net net, F f) const {
    const NetHome at = nets_[net];
    f(at.home, at.node);
    if (!has_inner_) return;
    const std::size_t first = tables_.shared() + cell(at.home).ports;
    if (at.node < first) return;
    FlatNode place = at.node - first;
    for (Place k = at.home; k != 0; k = places_[k].above) {
        const Cell& above = cell(places_[k].above);
        place += above.calls[places_[k].call].first_node;
        const NodeId node = inner_node(above, place);
        if (node != kNoId) f(places_[k].above, node);
    }
}

} // namespace spice::signal
