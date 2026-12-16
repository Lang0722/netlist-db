// The `.subckt` body that a statement is in.
#pragma once

#include <cstddef>
#include <string_view>

#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

// The deepest `.subckt` nesting parsed (file level is 1). A deeper one is a
// NestingTooDeep error and skipped, so code that walks the tree can recurse.
constexpr std::size_t kMaxNesting = 256;

struct OpenBody {
    Cursor header;            // the start of the `.subckt` statement (its `.`)
    std::string_view name;    // as written
    std::string_view keyword; // `subckt` or `macro`
    // The open bodies, this one included (1 at file level)
    std::size_t depth = 0;
    Subckt* subckt = nullptr; // the definition being read
};

} // namespace spice
