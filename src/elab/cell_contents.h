// What makes two cells one: all that the circuit keeps of their lines.
#pragma once

#include "elab/problem_list.h"
#include "spice/circuit.h"
#include "text/digest.h"

namespace spice {

// The contents of `cell` with the problems of its level. Left out: what follows from them (the
// devices that an F, H or K line names), and the line and the cell of each call, which the walk
// adds (`CellWalk::new_cell`).
Digest contents(const Cell& cell, const ProblemList::OfLevel& problems);

} // namespace spice
