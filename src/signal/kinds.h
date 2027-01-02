// Which device each line of a circuit stands for, and what it does to the nets on its pins.
//
// Most lines say it. An X line does not: in a design kit a transistor is often a cell, `X1 d g s b
// nch_mac w=1u l=28n`. The netlist may not have that cell, its text can be encrypted, or it wraps
// one M line and its parasitics. The designer has placed an NMOS all the same: a drawing shows one,
// and a signal goes through it as through one. So `Kinds` decides this once, for every answer.
//
// What speaks for a transistor: sizes on the X lines or as defaults of the cell, ports named `d g s
// b`, a cell with models of its own (no designer writes one), and its name (names.h). How many of
// these it takes depends on what the netlist shows of its inside. A cell that a designer has drawn
// around a transistor, `.subckt switch a b en vss`, has none of them: it is a block, as any other.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "signal/names.h"
#include "spice/circuit.h"

namespace spice::signal {

enum class Does : std::uint8_t {
    Nothing, // a K line
    Switch,  // a transistor: its gate lets the drain and the source meet
    Join,    // R, L: one signal is on both pins
    Couple,  // C
    Clamp,   // a diode
    Hold,    // V, P: it gives its pins their voltage
    Feed,    // I
    Follow,  // E, F, G, H: the first two pins follow the others
    Unknown, // a T, W, S, ... line, and a subckt that the deck does not define
    Cell,    // an instance of a cell that stands for no device
};

struct DeviceKind {
    static constexpr std::uint8_t kNone = 0xFF;

    Does does = Does::Unknown;
    char type = 0; // of a transistor: 'n', 'p', or 0 where nothing tells it
    // The kind of its line. Of an X line that stands for a device, the kind of line that such a
    // device has, and of any other X line SubcktCall
    RecordKind line = RecordKind::SubcktCall;
    // The places of its pins among the nodes of its line: the two that meet (the drain and the
    // source, the collector and the emitter), the gate (the base), and the body
    std::uint8_t first = 0;
    std::uint8_t second = 1;
    std::uint8_t gate = kNone;
    std::uint8_t body = kNone;

    bool is_mosfet() const { return line == RecordKind::Mosfet; }
    bool is_pmos() const { return is_mosfet() && type == 'p'; }
    // An X line that stands for no device: an instance of a cell (Does::Cell), or of one that the
    // netlist does not have (Does::Unknown)
    bool is_block() const { return line == RecordKind::SubcktCall; }
};

class Kinds {
  public:
    // The circuit must outlive this.
    explicit Kinds(const Circuit& circuit);

    // Of a device; also of an X line whose cell the netlist does not have
    DeviceKind of(const Device& device) const;
    // Of an X line with a cell
    const DeviceKind& of(const Call& call) const { return cells_[call.cell]; }
    // Of a line of a cell by its number: the devices (device_at), and behind them the calls
    DeviceKind of(const Cell& cell, std::size_t line) const;
    // What the instances of a cell are
    const DeviceKind& of_cell(CellId cell) const { return cells_[cell]; }

    // Calls `f(line, nodes, kind)` with each device of a cell, then with each call
    template <class F>
    void for_each_line(const Cell& cell, F f) const {
        for_each_list(cell, [&](const auto& list) {
            for (const auto& device : list) f(*device.line, device.nodes, of(device));
        });
        for (const Call& call : cell.calls) f(*call.line, call.nodes, of(call));
    }

  private:
    friend class KindFinder; // (kinds.cc)
    // The X lines without a cell that name one subckt
    struct Missing {
        std::size_t pins = 0; // of the first one
        bool has_size = false;
        DeviceKind kind;
    };

    const Circuit& circuit_;
    std::vector<char> types_;       // of the transistors with a model, by ModelId
    std::vector<Missing> missing_;  // by the ModelId of their name
    std::vector<DeviceKind> cells_; // by CellId
};

} // namespace spice::signal
