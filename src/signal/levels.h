// What the level of a net tells about the levels of others. The output of a NAND gate is low only
// while all its inputs are high, so two select signals of a decoder are never high together, and
// neither are a clock and its inverse.
#pragma once

#include <vector>

#include "signal/stages.h"

namespace spice::signal {

struct Level {
    Net net = 0;
    bool is_high = false;
};

// The levels that are there while some transistors are on
class LevelSet {
  public:
    void add(const std::vector<Level>& levels);
    bool has(const Level& level) const;

  private:
    std::vector<Level> levels_; // by net; the first one of a net stays
};

class LevelTable {
  public:
    // Both must outlive this.
    LevelTable(TieTable& ties, StageTable& stages) : ties_(ties), stages_(stages) {}

    // The levels without which the gates on the net do not take it up, or not down, as far as that
    // is known. What it meets through transistors does not count.
    std::vector<Level> needed(Net net, bool is_up);
    // A level, then those of other nets that come with it: back through the gates before it
    const std::vector<Level>& with(const Level& level);
    // The same for the level that turns a transistor on. `gate.type` is not 0.
    const std::vector<Level>& with(const Gate& gate) {
        return with(Level{gate.net, gate.type == 'n'});
    }

  private:
    bool is_static(Net net);

    TieTable& ties_;
    StageTable& stages_;
    PerNet<std::vector<Level>> low_, high_;
};

} // namespace spice::signal
