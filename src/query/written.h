// The statements of a level as written: its own and those of every branch of
// its `.if` blocks, in netlist order. The answers about a definition describe
// it as written; the hierarchy facts read the active branches only.
#pragma once

#include <cstddef>
#include <vector>

#include "spice/netlist.h"

namespace spice::query {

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

// The element lines of `level` as written
inline std::vector<const ElementLine*> written_elements(const Level& level) {
    std::vector<const ElementLine*> lines;
    auto add = [&](const ElementLine& line, bool) { lines.push_back(&line); };
    for_each_written(level, &Level::elements, &BlockPlace::elements, add);
    return lines;
}

} // namespace spice::query
