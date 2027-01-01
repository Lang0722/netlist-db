// What makes a supply: a source, a regulator, a transistor or a resistor to another supply, or the
// last stage of a charge pump. The gates that a supply feeds are not looked at, as they can be
// millions.
#pragma once

#include <cstdint>
#include <vector>

#include "signal/stages.h"
#include "text/flat_map.h"

namespace spice::signal {

class SupplyTable {
  public:
    struct Makers {
        std::vector<PinAt> sources; // of V, I, E, ... lines, and of blocks that drive it
        // To other supplies, one of those with the same gate (a power switch is many transistors),
        // and to the stages of a charge pump
        std::vector<Stage::Pass> passes;
    };

    // The ties must outlive this.
    explicit SupplyTable(TieTable& ties) : ties_(ties), tables_(ties.blocks().tables()) {}

    const Makers& of(Net net);
    // Whether something makes the supply `net` when `without` does not
    bool is_made(Net net, Net without);

  private:
    bool is_maker(CellId id, NodeId node, std::uint32_t line, std::uint32_t place) const;
    bool is_pumped(CellId id, NodeId node) const;
    bool has_maker(CellId id, NodeId node);
    void add_makers(Place at, NodeId node, Makers& makers);
    void add_maker(const PinAt& pin, Makers& makers);

    TieTable& ties_;
    const CellTables& tables_;
    FlatMap has_maker_; // by CellId and NodeId
    PerNet<Makers> makers_;
};

} // namespace spice::signal
