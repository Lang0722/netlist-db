// What the value of a line follows with no pin on it: the nodes in `v(...)` of an expression, and
// the source whose current an `i(...)`, an F line or an H line reads.
#pragma once

#include <cstdint>
#include <vector>

#include "spice/circuit.h"

namespace spice::signal {

// A line of a cell (its number, as in CellPins) and a node of the cell that its value follows
struct Read {
    std::uint32_t line = 0;
    NodeId node = 0;
};

// Of the cell `id`, in the order of the lines. A name that is not one of the cell itself is left
// out.
std::vector<Read> reads_of(const Circuit& circuit, CellId id);

} // namespace spice::signal
