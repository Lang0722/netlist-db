// The blocks of a file (`.subckt` ... `.ends`, `.data` ... `.enddata`,
// `.lib section` ... `.endl`), so that a block statement that fails can be
// skipped as a whole.
//
// When the first line of a block does not read, its body must not become a
// part of the level around it, and its closing line must not close that
// level. So the parser skips the block up to its closing line. The opening
// and closing lines of one kind of block are found in one pass over the
// file, on the first skip that needs them; then each skip is a look-up, so
// the skips of a file take linear time together, however many blocks fail.
#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

#include "parse/body.h"
#include "scan/cursor.h"

namespace spice {

enum class BlockKind {
    Subckt, // `.subckt` ... `.ends`, or `.macro` ... `.eom` (the keywords mix)
    Data,   // `.data` ... `.enddata`
    Lib,    // `.lib <section>` ... `.endl`
};

// The kind of the block statement that starts at `c`. False when the
// statement at `c` opens no block.
bool block_at(const Cursor& c, BlockKind& kind);

class Blocks {
  public:
    // The blocks of the file whose statements start at `file`. In a top
    // file (`top`), the blocks end at its `.end`: HSPICE reads no line
    // after it. `skip_prot` is ParseOptions::skip_prot.
    Blocks(const Cursor& file, bool top, bool skip_prot)
        : file_(file), top_(top), skip_prot_(skip_prot) {}

    // The place after a block statement whose first line, at `c`, failed:
    // after its first line and its body, up to and with its closing line. A
    // block of the same kind in the body nests. Without a closing line,
    // only the first line (with its `+` lines) is skipped.
    //
    // `body` is the body that `c` is in, or null at file level. For
    // `.subckt`, the closing `.ends` must leave one `.ends` for each open
    // body before the end of the file, or else it belongs to one of them.
    // A named `.ends` decides by its name first: it is the block's when it
    // names the failed `.subckt`, and the parent's when it names the
    // parent. For `.data` and `.lib` in a body, no `.subckt` or `.ends`
    // line can lie between the first line and the closing line, so the
    // skip does not pass the `.ends` of the body.
    //
    // These rules are for ill-formed decks only: a correct `.ends` ends
    // its body by position, not by name.
    Cursor skip(const Cursor& c, BlockKind kind, const OpenBody* body);

    // The place after a `.subckt` at `c` that is nested too deep: after
    // its body, up to and with its `.ends`, matched by nesting. Without a
    // `.ends`, the skip goes to the `.end` of a top file, else to the end
    // of the text. The result is always after `c`, so the parse moves on.
    Cursor skip_nested(const Cursor& c);

  private:
    // An opening or closing line of one kind of block
    struct Line {
        std::size_t start = 0; // the offset of the `.` of the line
        Cursor after;          // the place after the line and its `+` lines
        // The number of blocks open after this line, counted from the start
        // of the file (below 0 after more closing lines than opening lines)
        long level = 0;
        // For an opening line: its closing line (an index in `lines`),
        // matched by nesting, or kNoLine
        std::size_t close = kNoLine;
        // The name after `.subckt` or `.ends` (empty: none)
        std::string_view name;
    };
    static constexpr std::size_t kNoLine = static_cast<std::size_t>(-1);

    // The opening and closing lines of one kind of block, in file order
    struct Lines {
        bool scanned = false;
        std::vector<Line> lines;
        std::vector<long> min_level; // min_level[k]: the lowest level in lines[k..]
        bool has_end = false;        // the pass stopped at an `.end` statement
        Cursor end;                  // that statement
    };

    const Lines& lines(BlockKind kind);
    void scan(BlockKind kind, Lines& out) const;
    // The line of `lines` that starts at the offset of `c`, or kNoLine
    static std::size_t line_at(const Lines& lines, const Cursor& c);
    // The closing line of the block at `c`, or null when the block has no
    // closing line of its own
    static const Line* closing_line(const Lines& lines, const Cursor& c, const OpenBody* body);

    Cursor file_;
    bool top_;
    bool skip_prot_;
    Lines lines_[3]; // by BlockKind
};

} // namespace spice
