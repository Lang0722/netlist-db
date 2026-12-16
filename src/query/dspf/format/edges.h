// Where the `*|NET` blocks of a file start and end (`BlockEdges`): the
// one rule that both passes over a file follow, so the first pass (the
// facts, facts.h) and the second (the blocks, scanner.h) see the same
// blocks.
//
// A block starts at a `*|NET` line with a name and ends at the next
// `*|NET`, at `.ENDS` (or `.EOM`), at a `*` comment that holds `Instance
// Section`, or at an element line that is not R or C. The other lines
// (records, comments, `+` and `$` lines, the other `.` lines, and the R
// and C lines) are inside the block that is open, or outside the blocks.
// The rule also follows the definitions that are open (`.SUBCKT` or
// `.MACRO` to `.ENDS` or `.EOM`): the definition of a line is the last
// one open.
#pragma once

#include <cstdint>
#include <vector>

#include "query/dspf/format/syntax.h"

namespace spice::query::dspf {

// What a line is to the blocks
enum class Edge : std::uint8_t {
    Start,   // a `*|NET` line: it ends the block that is open, and starts one
    Inside,  // a line inside the block that is open
    End,     // a line that ends the block that is open; it is outside the blocks
    Outside, // a line outside the blocks
};

// The definition that holds a line of a file: the line of its `.SUBCKT`
// (or `.MACRO`) in the file, or `kTopLevelLines` for the lines of no
// definition; `kNoDefLine` is "no line".
using DefLine = std::uint32_t;
constexpr DefLine kTopLevelLines = 0;
constexpr DefLine kNoDefLine = UINT32_MAX;

// The state of the rule over the lines of a file, in order
class BlockEdges {
  public:
    // What the line `number`, of kind `kind`, is to the blocks. For
    // `Edge::Start`, `record` is its `*|NET` record.
    Edge line(std::uint32_t number, const Kind& kind, Record& record);

    // The definition that holds the current line (the last one open)
    DefLine def_line() const { return open_.empty() ? kTopLevelLines : open_.back(); }

  private:
    bool in_block_ = false;
    std::vector<std::uint32_t> open_; // the lines of the definitions open at this line
};

} // namespace spice::query::dspf
