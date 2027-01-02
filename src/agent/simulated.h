// What a netlist simulates, in lines: its analyses, with the numbers that their own lines do not
// show, what they measure and write, the corner, the options and the parameters.
#pragma once

#include "agent/bench.h"
#include "agent/words.h"

namespace spice::agent {

Texts simulated(Bench& bench);

} // namespace spice::agent
