// The levels inside a level, as written: which branch of an `.if` block is
// active plays no part (spice/levels.h has `in_order` for the active ones).
#pragma once

#include "spice/netlist.h"

namespace spice {

// Calls `f` with `level` and with every branch of its `.if` blocks, nested
// ones too
template <class F>
void for_each_branch(const Level& level, F&& f) {
    f(level);
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) for_each_branch(branch.level, f);
    }
}

// The same, and with the bodies of the definitions written at each of them.
// A level comes before what is inside it, its branches before its bodies.
template <class F>
void for_each_level(const Level& level, F&& f) {
    f(level);
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) for_each_level(branch.level, f);
    }
    for (const SubcktDef& def : level.subckts) for_each_level(def.body, f);
}

} // namespace spice
