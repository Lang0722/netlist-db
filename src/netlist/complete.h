// What a netlist uses and does not have, from further files: a netlist of
// Virtuoso can come without the models and the cells of its libraries.
#pragma once

#include <vector>

#include "spice/netlist.h"

namespace spice {

// Takes from `others` the cells that `netlist` uses and does not define, with
// those that they use in turn, and the models, parameters, functions and global
// nets that it does not have. Nothing else: no element, no command and no cell
// beside. Of several that have one, the first gives it. Their files must live
// as long as `netlist`, as its own do.
void complete(Netlist& netlist, std::vector<Netlist> others);

} // namespace spice
