// The small cells of a circuit as steps of a trace. What an inverter, a flip-flop or an op-amp does
// to a signal is computed once for the cell, from its transistors, and then used for each of its
// instances: which pins follow which, and where a state is between them.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "signal/cell_tables.h"
#include "spice/circuit.h"

namespace spice::signal {

// A pin that another pin of the cell follows. The nodes of this file are those of the cell: its
// ports, and the shared nodes.
struct ModelInput {
    NodeId node = 0;
    std::int8_t sense = 0;  // 1: the other pin goes up with it, -1: down, 0: either
    bool is_strong = false; // it turns the other pin on and off by itself, as the input of a gate
    bool is_held = false;   // only a state passes it on
    bool is_way = false;    // the signal comes through transistors that are on, and no gate
};

// A pin that turns transistors on and off. `type`: 'n' where they are on only while it is high, 'p'
// where they are only while it is low, 0 where it is not that simple
struct ModelGate {
    NodeId node = 0;
    char type = 0;
};

// Two pins that meet through transistors or resistors alone, as those of a transmission gate
struct ModelJoin {
    NodeId to = 0;
    // 'n' or 'p' of the transistors, 'b' for both, '-' for none (a resistor), '?' for others
    char type = '-';
    std::vector<ModelGate> gates;
};

// Of transistors of two such types together
inline char both_types(char a, char b) {
    if (a == '-' || a == b) return b;
    return b == '-' ? a : 'b';
}

struct PinModel {
    bool drives = false;    // something in the cell gives it a voltage
    bool is_fed = false;    // only a net inside that it meets through transistors: a bit line
    bool is_static = false; // whatever the inputs are, as the output of a gate
    bool is_load = false;   // only by a pull-up or another load: Stage::is_load
    bool is_read = false;   // another pin follows it
    bool ends = false;      // a gate in the cell reads it, and no other pin follows
    std::vector<ModelInput> inputs;
    std::vector<ModelJoin> joins;
    // Of a pin that the cell drives, as far as it is known: while the transistors of one of these
    // are off, nothing takes the pin up, and nothing takes it down. A tristate output has its
    // enable pins in both.
    std::vector<ModelGate> needs_up;
    std::vector<ModelGate> needs_down;
    // Whether the pin `node` is a gate for this one: it decides it, and does not only meet it
    // through transistors
    bool follows_gate(NodeId node) const;
};

struct BlockModel {
    std::vector<PinModel> pins; // by node: the shared nodes, then the ports
    std::vector<NodeId> rails;  // the ports that are its supplies
    bool has_state = false;
};

class Blocks {
  public:
    // As CellTables takes them
    Blocks(const Circuit& circuit, const Kinds& kinds,
           const std::vector<std::vector<NodeId>>& joined = {}, bool has_meters = true);
    ~Blocks();

    const CellTables& tables() const { return tables_; }
    // Of a cell that is no device. Null for one that is not one step: the steps are in it. One step
    // is a cell of at most 200 transistors, when no cell in it holds a state by itself.
    const BlockModel* model(CellId id);

  private:
    enum class State : std::uint8_t { New, Opened, Step };
    void make(CellId id);

    const CellTables tables_;
    std::vector<State> states_; // by CellId
    std::vector<std::unique_ptr<BlockModel>> models_;
};

} // namespace spice::signal
