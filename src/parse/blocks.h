// The blocks of a file (`.subckt` ... `.ends`, `.data` ... `.enddata`, `.lib
// section` ... `.endl`), so that a block whose first line fails is skipped
// whole: its body must not join the level around it, nor its closing line
// close that level. One pass per block kind, on the first skip that needs it,
// makes every skip a look-up: linear time however many blocks fail.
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

// False when the statement at `c` opens no block
bool block_at(const Cursor& c, BlockKind& kind);

class Blocks {
  public:
    // In a top file (`top`) the blocks end at `.end`: HSPICE reads no line
    // after it.
    Blocks(const Cursor& file, bool top, bool skip_prot)
        : file_(file), top_(top), skip_prot_(skip_prot) {}

    // The place after the block whose first line, at `c`, failed, with its
    // closing line; blocks of the same kind nest. Without a closing line,
    // only the first line (with its `+` lines) is skipped.
    //
    // `body` is the body `c` is in, or null at file level. For ill-formed
    // decks only (a correct `.ends` ends its body by position):
    // - the closing `.ends` must leave one `.ends` for each open body;
    // - a named `.ends` is the block's when it names the failed `.subckt`,
    //   and the parent's when it names the parent;
    // - in a body, no `.subckt` or `.ends` line can lie inside a `.data` or
    //   `.lib` block, so the skip does not pass the `.ends` of the body.
    Cursor skip(const Cursor& c, BlockKind kind, const OpenBody* body);

    // The place after a `.subckt` at `c` nested too deep, with its `.ends`
    // matched by nesting; without one, the `.end` of a top file or the end of
    // the text. Always after `c`, so the parse moves on.
    Cursor skip_nested(const Cursor& c);

  private:
    // An opening or closing line of one kind of block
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
    // The line that starts at `c`, or kNoLine
    static std::size_t line_at(const Lines& lines, const Cursor& c);
    // For a `.subckt` that failed in `body`: whether the `.ends` matched by
    // nesting is its own
    static bool ends_own_subckt(const Lines& subckts, std::size_t opening, std::size_t closing,
                                const OpenBody& body);
    // A `.subckt` or `.ends` line starts after offset `from` and before `to`
    bool subckt_line_between(std::size_t from, std::size_t to);

    Cursor file_;
    bool top_;
    bool skip_prot_;
    Lines lines_[3]; // by BlockKind
};

} // namespace spice
