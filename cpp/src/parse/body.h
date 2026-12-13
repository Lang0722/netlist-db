// The `.subckt` body that a statement is in.
#pragma once

#include <cstddef>
#include <string_view>

#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

// The deepest `.subckt` nesting that is parsed: a definition at file level
// is level 1. A deeper `.subckt` is one NestingTooDeep error, and its
// definition is skipped, so that code that walks the tree can recurse.
constexpr std::size_t kMaxNesting = 256;

struct OpenBody {
    Cursor header;            // the start of the `.subckt` statement (its `.`)
    std::string_view name;    // the name of the subckt, as written
    std::string_view keyword; // `subckt` or `macro`: the keyword of the header
    // The number of open bodies, this one included (1 for a definition at
    // file level)
    std::size_t depth = 0;
    Subckt* subckt = nullptr; // the definition that is being read
};

} // namespace spice
