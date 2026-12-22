// The subckts that an instance path can re-enter: those on a cycle of
// calls, and those whose lines lead to one.
#pragma once

#include <unordered_set>

#include "spice/netlist.h"

namespace spice {

// A call goes by name, so this also holds every subckt with the name of one.
// Only under these subckts do the counts of an instance depend on the path
// above it.
std::unordered_set<const SubcktDef*> reentrant_subckts(const Netlist& netlist);

} // namespace spice
