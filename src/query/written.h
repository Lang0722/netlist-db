// The statements of a level as written: its own and those of every branch of
// its `.if` blocks, in netlist order. The answers about a definition describe
// it as written; the hierarchy facts read the active branches only.
#pragma once

#include <cstddef>
#include <vector>

#include "netlist/level_walk.h"
#include "spice/netlist.h"

namespace spice::query {

// The element lines of `level` as written
inline std::vector<const ElementLine*> written_elements(const Level& level) {
    std::vector<const ElementLine*> lines;
    auto add = [&](const ElementLine& line, bool) { lines.push_back(&line); };
    for_each_written(level, &Level::elements, &BlockPlace::elements, add);
    return lines;
}

} // namespace spice::query
