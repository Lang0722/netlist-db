// The stage of a net: the transistors around it, as far as the supplies and the next signals, with
// the nets between them. The ways to a supply make it a gate or an amplifier; the others lead
// through a transmission gate or onto a bit line.
#pragma once

#include <cstdint>
#include <vector>

#include "signal/ties.h"

namespace spice::signal {

struct Stage {
    // The ends of the ways where the gate is
    static constexpr std::uint8_t kNDown = 1, kNUp = 2, kPDown = 4, kPUp = 8;
    struct Way {
        Gate gate;
        std::uint8_t ends = 0;
        // Whether a transistor of this type ('n' or 'p') is there
        bool has(char type) const {
            return (ends & (type == 'n' ? kNDown | kNUp : kPDown | kPUp)) != 0;
        }
    };
    // A way to a net that is no supply
    struct Pass {
        Net to = 0;
        PinAt at;  // the pin at this net
        PinAt far; // the pin at the other one
        std::vector<Gate> gates;
        std::vector<Net> between; // the nets inside the stage that are on a way to a supply too
    };
    struct Rail {
        Net net = 0;
        PinAt at; // the first pin of the stage on it
    };
    std::vector<Way> ways; // to the supplies, one for each net that is a gate there
    std::vector<Pass> passes;
    std::vector<Rail> rails; // the supplies at the ends, without the ground
    PinAt at;               // the first pin on a way to a supply
    bool up = false;        // a way to a power supply
    bool down = false;      // a way to a ground
    bool is_static = false; // one of the two is always on
};

// Two ways that are never on at the same time: a net is the gate of an N transistor in one and that
// of a P transistor in the other.
bool exclude(const std::vector<Gate>& a, const std::vector<Gate>& b);

class StageTable {
  public:
    // The ties must outlive this.
    explicit StageTable(TieTable& ties) : ties_(ties) {}

    const Stage& of(Net net);
    // The same where its ways do not go through the nets `closed`, nor through a transistor of `off`
    // (its gate and its type say which)
    Stage without(Net net, const std::vector<Net>& closed, const std::vector<Gate>& off);
    // Whether the net is inside a stage: only transistors of one type meet there, and nobody reads
    // it
    bool is_inner(Net net);

  private:
    TieTable& ties_;
    PerNet<Stage> stages_;
    std::vector<std::uint8_t> inner_; // by net: 0 not known, 1 no, 2 yes
};

} // namespace spice::signal
