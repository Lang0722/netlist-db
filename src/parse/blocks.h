// The `.subckt` ... `.ends` blocks of a file, so that a block whose first line
// fails is skipped whole: its body must not join the level around it, nor its
// closing line close that level. One pass, on the first skip that needs it,
// makes every skip a look-up: linear time however many blocks fail.
#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

#include "parse/body.h"
#include "scan/cursor.h"

namespace spice {

class Blocks {
  public:
    // In a top file (`top`) the blocks end at `.end`: HSPICE reads no line
    // after it.
    Blocks(const Cursor& file, bool top, bool skip_prot)
        : file_(file), top_(top), skip_prot_(skip_prot) {}

    // The place after the block whose first line, at `c`, failed, with its
    // closing line. Without a closing line, only the first line (with its `+`
    // lines) is skipped.
    //
    // `bodies`: the open bodies `c` is in, innermost last. For ill-formed
    // decks only (a correct `.ends` ends its body by position):
    // - the closing `.ends` must leave one `.ends` for each open body;
    // - a named `.ends` is the block's when it names the failed `.subckt`,
    //   and the parent's when it names the parent.
    Cursor skip(const Cursor& c, const std::vector<OpenBody>& bodies);

    // The place after a `.subckt` at `c` nested too deep, with its `.ends`
    // matched by nesting; without one, the `.end` of a top file or the end of
    // the text. Always after `c`, so the parse moves on.
    Cursor skip_nested(const Cursor& c);

  private:
    // An opening or closing line
    struct Line {
        std::size_t start = 0; // the offset of the `.` of the line
        Cursor after;          // after the line and its `+` lines
        // The blocks open after this line, counted from the start of the file
        // (below 0 after more closing lines than opening lines)
        long level = 0;
        // An opening line: its closing line in `lines`, by nesting, or kNoLine
        std::size_t close = kNoLine;
        std::string_view name; // after `.subckt` or `.ends`; empty: none
    };
    static constexpr std::size_t kNoLine = static_cast<std::size_t>(-1);

    // Fills the members after `scanned_`
    void scan();
    // The line that starts at `c`, or kNoLine
    std::size_t line_at(const Cursor& c) const;
    // For a `.subckt` that failed in `bodies`: whether the `.ends` matched by
    // nesting is its own
    bool ends_own_subckt(std::size_t opening, std::size_t closing,
                         const std::vector<OpenBody>& bodies) const;

    Cursor file_;
    bool top_;
    bool skip_prot_;
    bool scanned_ = false;
    std::vector<Line> lines_;     // in file order
    std::vector<long> min_level_; // min_level_[k]: the lowest level in lines_[k..]
    bool has_end_ = false;        // the pass stopped at an `.end` statement
    Cursor end_;                  // that statement
};

} // namespace spice
