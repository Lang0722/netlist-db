// The nets that hold a state: those of a loop of two gates, or of two gates with a transmission
// gate between them, where no inversion is left in all. The cross-coupled inverters of a latch or a
// bit are one, and so are the two NAND gates of an SR latch.
#pragma once

#include <cstdint>
#include <vector>

#include "signal/stages.h"

namespace spice::signal {

class StateTable {
  public:
    // The stages and the ties must outlive this.
    StateTable(TieTable& ties, StageTable& stages) : ties_(ties), stages_(stages) {}

    bool has(Net net);
    // Of two nets that hold a state: whether it is the same one
    bool is_one_loop(Net a, Net b) { return top_of(a) == top_of(b); }

    // A net of a loop. `sense`: 1 where it is high together with the first one, else -1
    struct Member {
        Net net = 0;
        int sense = 1;
    };
    // The nets that hold the state of `net`, itself first
    std::vector<Member> loop_of(Net net);

  private:
    // A net that another one follows at once
    struct Edge {
        Net from = 0;
        int sense = 0;
        bool is_gate = false;
    };
    void read_edges(Net net, std::vector<Edge>& edges);
    bool find_loop(std::vector<Net>& path, int sense, bool has_gate);
    Net top_of(Net net);

    TieTable& ties_;
    StageTable& stages_;
    std::vector<std::uint8_t> known_; // by net: 0 not known, 1 no, 2 yes
    std::vector<Net> loops_;          // by net: another net of its loop, up to one that stands for it
};

} // namespace spice::signal
