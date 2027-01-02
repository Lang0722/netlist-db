// Which way a signal goes through a transistor or a resistor between two nets. The netlist does not
// say it, so this looks at what drives the two sides. A latch reads the net at its transmission
// gate and does not drive it; the bits of a RAM drive their bit line, and it writes them.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

#include "signal/levels.h"
#include "signal/states.h"

namespace spice::signal {

class Feeds {
  public:
    // All four must outlive this.
    Feeds(TieTable& ties, StageTable& stages, StateTable& states, LevelTable& levels)
        : ties_(ties), stages_(stages), states_(states), levels_(levels) {}

    // Whether the net at the other side of a pass can give `net` its voltage. `in_loop`: `net`
    // holds a state, and what other states drive does not count: the bits of a RAM on one bit line
    // do not write each other.
    bool gives(const Stage::Pass& pass, Net net, bool in_loop);
    // The same for the net at the other side of a capacitor
    bool gives_by_capacitor(Net from, Net net);
    // Whether gates outside of its loop can write both states of `net`
    bool is_written_by_gates(Net net);
    // Whether a gate reads the net
    bool is_passed_on(Net net);
    // Whether nothing in its stage holds the net while switches are off, so that it follows what is
    // behind a capacitor
    bool can_float(Net net);

  private:
    // A net that transistors or resistors lead to
    struct Reached {
        Net net = 0;
        Net from = 0;
        std::vector<Gate> gates; // of those between the two
        // All the way through resistors, or transistors that have their gate on the net before them
        bool by_load = false;
        bool by_capacitor = false;
        LevelSet on; // while the transistors on the way are on
    };

    // A state, and a net beside its loop that it may drive through these transistors
    struct Outlet {
        Net state = 0;
        Net to = 0;
        std::vector<Gate> gates;

        bool operator<(const Outlet& other) const;
    };
    enum class Answer : std::uint8_t { Open, No, Yes };

    bool is_fed(Reached first, bool in_loop, std::vector<Outlet>* outlets);
    bool is_load(Net from, const std::vector<Gate>& gates);
    bool is_driven(const Reached& at, bool in_loop);
    const Stage& stage_from(const Reached& at, Stage& own);
    bool is_keeper(const Stage::Way& way, Net net);
    bool is_off(const PinAt& pin, const LevelSet& on);

    bool is_in_loop(Net net, Net of) { return states_.has(net) && states_.is_one_loop(net, of); }
    bool is_held(const Reached& at);
    bool drives_out(Outlet asked);
    bool drives_alone(const Outlet& asked, std::vector<Outlet>& writers);
    std::uint8_t written_by_gates(const StateTable::Member& member);
    bool is_read_outside(Net net);
    bool leads_outside_of(Net net, Net loop);

    void add_on(const std::vector<Gate>& gates, LevelSet& on);
    bool excludes(const LevelSet& on, const std::vector<Gate>& gates);

    Flat& flat() { return ties_.flat(); }

    TieTable& ties_;
    StageTable& stages_;
    StateTable& states_;
    LevelTable& levels_;
    std::map<Outlet, Answer> outlets_; // what `drives_out` found
};

} // namespace spice::signal
