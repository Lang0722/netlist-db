// Which way a signal goes through a transistor or a resistor between two nets. The netlist does not
// say it, so this looks at what drives the two sides. A latch reads the net at its transmission
// gate and does not drive it; the bits of a RAM drive their bit line, and it writes them.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "signal/states.h"

namespace spice::signal {

class Feeds {
  public:
    // All three must outlive this.
    Feeds(TieTable& ties, StageTable& stages, StateTable& states)
        : ties_(ties), stages_(stages), states_(states) {}

    // Whether the net at the other side of a pass can give `net` its voltage. `in_loop`: `net` holds
    // a state, and what other states drive does not count: the bits of a RAM on one bit line do not
    // write each other.
    bool gives(const Stage::Pass& pass, Net net, bool in_loop);

  private:
    // A net with the signal of another one, or the opposite of it
    struct Copy {
        Net net = 0;
        int sense = 0; // 0: there is none
    };

    bool is_fed(Net net, Net without, const std::vector<Gate>& gates, bool in_loop);
    bool is_driven(Net net, const std::vector<Gate>& on, bool in_loop);
    bool is_keeper(const Stage::Way& way, Net net);
    bool is_off(const PinAt& pin, const std::vector<Gate>& on);

    bool is_in_loop(Net net, Net of) { return states_.has(net) && states_.is_one_loop(net, of); }
    bool is_held(Net at, const std::vector<Gate>& on);
    bool drives_out(Net at, Net to);
    std::uint8_t written_by_gates(const StateTable::Member& member);
    bool is_read_outside(Net net);
    bool leads_outside_of(Net net, Net loop);

    bool excludes(const std::vector<Gate>& a, const std::vector<Gate>& b);
    Copy followed(Net net);
    const std::vector<Copy>& copies_of(Net net);

    Flat& flat() { return ties_.flat(); }

    TieTable& ties_;
    StageTable& stages_;
    StateTable& states_;
    PerNet<std::vector<Copy>> copies_;
    std::size_t searched_ = 0; // the nets that the question at hand has looked at
};

} // namespace spice::signal
