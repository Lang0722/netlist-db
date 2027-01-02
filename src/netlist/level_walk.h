// The levels inside a level, as written: which branch of an `.if` block is
// active plays no part (spice/levels.h has `in_order` for the active ones).
#pragma once

#include <cstddef>
#include <vector>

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

// Calls `f(item, in_branch)` with each item of the list `list` of `level` and
// of every branch of its `.if` blocks, nested ones too, in netlist order.
// `in_branch`: the item is in a branch.
//     for_each_written(level, &Level::elements, &BlockPlace::elements, f)
template <class T, class F>
void for_each_written(const Level& level, std::vector<T> Level::*list,
                      std::size_t BlockPlace::*place, F& f, bool in_branch = false) {
    const std::vector<T>& items = level.*list;
    std::size_t from = 0;
    for (const IfBlock& block : level.blocks) {
        for (const std::size_t to = block.at.*place; from < to; ++from) f(items[from], in_branch);
        for (const IfBranch& branch : block.branches) {
            for_each_written(branch.level, list, place, f, true);
        }
    }
    for (; from < items.size(); ++from) f(items[from], in_branch);
}

// Sets the parent of each definition at `level`, which is in the definition
// `parent` (null: at the top), and of those in them. For a level whose
// definitions move no more
inline void link_parents(Level& level, const SubcktDef* parent) {
    for (SubcktDef& def : level.subckts) {
        def.parent = parent;
        link_parents(def.body, &def);
    }
    for (IfBlock& block : level.blocks) {
        for (IfBranch& branch : block.branches) link_parents(branch.level, parent);
    }
}

} // namespace spice
