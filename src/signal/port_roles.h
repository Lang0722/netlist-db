// Which ports of a cell are its inputs and which its outputs. A netlist does not say it, and the
// transistors on them do.
#pragma once

#include <cstdint>
#include <vector>

#include "signal/blocks.h"

namespace spice::signal {

enum class PortRole : std::uint8_t {
    Unused, // no device is on it
    Supply, // also a well: only the bodies of transistors are on it
    In,     // the cell reads it
    Out,    // something in the cell gives it its voltage; also a supply that is made there
    // It can be either: the cell reads it and can let go of it, as of a pad; it holds a state that
    // the cell alone does not write; it meets a state or another port through transistors or
    // resistors alone, as a bit line does and both sides of a transmission gate. Or it has only
    // capacitors or loads, or a line whose subckt the deck does not have
    Both,
};

class PortRoles {
  public:
    // The blocks must outlive this.
    explicit PortRoles(Blocks& blocks)
        : blocks_(blocks), roles_(blocks.tables().circuit().cells.size()) {}

    // Of the ports of a cell in the order of `ports_of`; worked out at the first question about the
    // cell
    const std::vector<PortRole>& of(CellId id);

  private:
    Blocks& blocks_;
    std::vector<std::vector<PortRole>> roles_; // by CellId
};

} // namespace spice::signal
