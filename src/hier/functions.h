// The `.param` functions that a level defines.
#pragma once

#include <string>
#include <unordered_set>

#include "spice/netlist.h"

namespace spice {

// Adds their names, in lower case: those of `level` and of every branch of
// its `.if` blocks
void add_functions(const Level& level, std::unordered_set<std::string>& names);
// The same for the body of `def`, and those of its `.subckt` line
void add_functions(const SubcktDef& def, std::unordered_set<std::string>& names);

} // namespace spice
