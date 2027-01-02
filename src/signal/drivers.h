// What decides the voltage of a net: the transistors, gates and sources that drive it, and the nets
// that they follow. It is read from the connections alone, as an engineer reads a schematic:
//   - A net goes up and down through transistors to the supplies. Those on a way to a supply, with
//     the nets between them, are one stage, and the net follows their gates.
//   - Through a transistor whose other side is no supply (a transmission gate, a bit line), a net
//     follows the net there, when that one has something to drive it. The output of a gate is
//     never driven this way.
//   - A loop of two gates, or of a gate, another and a transmission gate, holds a state: a latch.
//   - Through a capacitor a net follows the other side when nothing holds it: a sampling switch, a
//     charge pump. Not through the capacitors of wires.
// docs/QUERIES.md, "Following a signal", has the rules with their limits.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "signal/feeds.h"
#include "signal/states.h"
#include "signal/supplies.h"

namespace spice::signal {

// A net that a driver follows. It is a supply only where something in the circuit makes that supply
// and the net comes from there: the output of a regulator, and the divider that senses it.
struct Input {
    Net net = 0;
    PinAt at; // where it goes in
    std::int8_t sense = 0;
    bool is_strong = false;
    bool is_held = false;
    bool is_way = false; // (these four: as in ModelInput)
};

enum class Through : std::uint8_t {
    Gates,     // transistors to the supplies
    Pass,      // transistors or resistors to another net
    Block,     // an instance that is one step
    Source,    // a V, P or I line
    Follow,    // an E, F, G or H line
    Capacitor, // of a net that can float: nothing but switches, resistors or a pull-up is on it
    Unknown,
};

struct Driver {
    Through through = Through::Gates;
    PinAt at; // the pin that gives the net its voltage
    std::vector<Input> inputs;
    const Stage::Pass* pass = nullptr;
};

struct Decision {
    std::vector<Driver> drivers;
    std::vector<Net> loop;  // the nets that hold a state with it, itself first; empty: none
    bool up = false;        // something takes it to a power supply, and not only another net
    bool down = false;      // and to a ground
    bool is_static = false; // and one of the two is always on
    bool is_load = false;   // nothing but loads is on the net: Stage::is_load
};

class Drivers {
  public:
    // From the root of the circuit, or from a cell. The blocks must outlive this.
    Drivers(Blocks& blocks, CellId top)
        : ties_(blocks, top), stages_(ties_), states_(ties_, stages_), levels_(ties_, stages_),
          feeds_(ties_, stages_, states_, levels_), supplies_(ties_) {}
    Drivers(const Drivers&) = delete;
    Drivers& operator=(const Drivers&) = delete;

    Flat& flat() { return ties_.flat(); }
    TieTable& ties() { return ties_; }
    StageTable& stages() { return stages_; }
    LevelTable& levels() { return levels_; }

    // Of a supply: what makes it (a source, a regulator, a switch from another supply), and not the
    // gates that it feeds
    const Decision& decide(Net net);
    // The nets whose decision lists `net`, without those inside a stage. `net` is no supply; one of
    // those found can be, where `net` switches it.
    void followers(Net net, std::vector<Net>& found);

    // Of two nets: 1 when they hold one state and are high together, -1 when one is high while the
    // other is low, else 0
    int sense_between(Net net, Net other);

  private:
    void add_source(Net net, const PinAt& pin, Decision& decision);
    void add_stage(const Stage& stage, Decision& decision);
    void add_divided(const Stage& stage, Driver& driver);
    void add_block(const PinAt& pin, Decision& decision);
    void add_pass(Net net, const Stage::Pass& pass, Decision& decision);
    void add_capacitors(Net net, Decision& decision);
    Decision decide_net(Net net, bool in_loop);
    Decision decide_loop(Net net);
    Decision decide_supply(Net net);
    void moved_pins(Net net, std::vector<PinAt>& pins);

    TieTable ties_;
    StageTable stages_;
    StateTable states_;
    LevelTable levels_;
    Feeds feeds_;
    SupplyTable supplies_;
    PerNet<Decision> decisions_;
};

} // namespace spice::signal
