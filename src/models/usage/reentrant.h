// The subckts that an instance path can re-enter: those on a cycle of
// calls, and those whose lines lead to one.
#pragma once

#include <unordered_set>

#include "spice/netlist.h"

namespace spice {

// The subckts of the netlist under `top` on a cycle of calls, and those
// whose lines lead to such a cycle. A call goes by name, so this holds
// each subckt that an instance path can re-enter (and every subckt that
// has the name of one). Only under these subckts do the counts of an
// instance depend on the path above it.
std::unordered_set<const SubcktDef*> reentrant_subckts(const Level& top);

} // namespace spice
