// What is on a net of the flat circuit: the pins of its devices and blocks, and what each does to
// the net.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

#include "signal/blocks.h"
#include "signal/flat.h"

namespace spice::signal {

// A transistor by its gate
struct Gate {
    Net net = 0;
    char type = 0; // 'n', 'p', or 0
    PinAt at;
};

// Two nets that meet: through a transistor, a resistor, or a cell of transmission gates
struct Link {
    Net to = 0;
    PinAt at;                // its pin on this net
    PinAt far;               // its pin on the other one
    char type = '-';         // of its transistors, as ModelJoin has it
    std::vector<Gate> gates; // without those that a supply keeps on
};

struct Ties {
    std::vector<Link> links;
    std::vector<PinAt> blocks;     // that drive the net
    std::vector<PinAt> sources;    // V, P, I, E, F, G and H lines
    std::vector<PinAt> capacitors; // the other pins of them, without those of wires
    std::vector<PinAt> unknown;
    std::vector<PinAt> ends; // of the blocks where a signal goes in and no pin follows it
    bool is_read = false;    // the gate of a transistor is on it, or the input of a block
};

// An element for each net that was asked for. A reference to one stays good.
template <class T>
class PerNet {
  public:
    T* find(Net net) {
        return net < places_.size() && places_[net] != 0 ? &items_[places_[net] - 1] : nullptr;
    }
    T& add(Net net, T item) {
        if (net >= places_.size()) places_.resize(net + net / 2 + 16, 0);
        items_.push_back(std::move(item));
        places_[net] = static_cast<std::uint32_t>(items_.size());
        return items_.back();
    }

  private:
    std::vector<std::uint32_t> places_; // from 1; 0: none
    std::deque<T> items_;
};

class TieTable {
  public:
    // From the root of the circuit, or from a cell. The blocks must outlive this.
    TieTable(Blocks& blocks, CellId top);

    Flat& flat() { return flat_; }
    Blocks& blocks() { return blocks_; }
    // The instance, and those above it, is no step: what is in it are the steps.
    void open(Place at);
    // That of the block which a call makes; null when the steps are in the instance
    const BlockModel* model_at(Place above, std::uint32_t call);

    const Ties& on(Net net);
    // That of the block which has the pin
    const BlockModel& model_of(const PinAt& pin) const;
    const PinModel& pin_model(const PinAt& pin) const { return model_of(pin).pins[pin.pin]; }

    // The pins that this can look at, and whether they were not enough: then the answers after
    // that are not whole.
    void set_limit(std::size_t pins) { limit_ = pins; }
    bool is_cut() const { return is_cut_; }

    // Calls `f(pin, kind, model)` for the pins on a net in the instances that are open. `model` is
    // that of the block that has the pin, or null for a device.
    template <class F>
    void for_each_pin(Net net, F f);

  private:
    template <class F>
    void visit(Place at, NodeId node, F& f);

    void add_device(Net net, const PinAt& pin, const DeviceKind& kind, Ties& ties);
    void add_block(Net net, const PinAt& pin, const BlockModel& model, Ties& ties);

    Blocks& blocks_;
    const CellTables& tables_;
    Flat flat_;
    std::vector<Place> opened_;
    std::size_t limit_ = 50'000'000;
    std::size_t work_ = 0;
    bool is_cut_ = false;
    PerNet<Ties> ties_;
};

template <class F>
void TieTable::for_each_pin(Net net, F f) {
    flat_.for_each_level(net, [&](Place at, NodeId node) { visit(at, node, f); });
}

// The pins of the lines of one instance, and of the open ones in it
template <class F>
void TieTable::visit(Place at, NodeId node, F& f) {
    const CellTable& table = flat_.table(at);
    tables_.for_each_pin(flat_.cell_id(at), node, [&](std::uint32_t line, std::uint32_t pin) {
        if (is_cut_ || ++work_ > limit_) {
            is_cut_ = true;
            return;
        }
        const DeviceKind& kind = table.kinds[line];
        const std::uint32_t call = line - table.devices; // (of a device no number)
        if (kind.does != Does::Cell) {
            // (a cell that is one device, but a line above names a node in it: the tap of a
            // divider)
            if (line >= table.devices && flat_.is_named_inside(at, call)) {
                visit(flat_.child(at, call), static_cast<NodeId>(tables_.shared() + pin), f);
            } else {
                f(PinAt{at, line, pin}, kind, nullptr);
            }
            return;
        }
        if (const BlockModel* model = model_at(at, call)) {
            f(PinAt{at, line, pin}, kind, model);
        } else {
            visit(flat_.child(at, call), pin, f);
        }
    });
}

} // namespace spice::signal
