// The second pass over a file, a block at a time: each `*|NET` block is held
// until it ends (edges.h), classified (classify.h), given to the caller and
// dropped. A block over the limit is not held: its lines and records are
// counted as they come, unchecked. So memory is bounded by the limit plus
// one line.
//
// The parser reads every line but the parasitic R and C lines with their
// `+` lines and the comment and record lines after them. Line 1 is always
// read (it can be the title).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "dspf/format/block.h"
#include "dspf/format/classify.h"
#include "dspf/format/edges.h"
#include "dspf/format/facts.h"
#include "dspf/format/lines.h"
#include "spice/text.h"
#include "text/line_map.h"

namespace spice::dspf {

// The most bytes of one block held to classify it; its offsets fit 32 bits.
constexpr std::size_t kBlockLimit = std::size_t{256} << 20;

// The text that the parser reads: the file without its parasitic lines. The
// first non-UTF-8 line and the first lone-CR line stay, blank if left out, so
// the warnings name them.
struct ParserText {
    DecodedText& text;
    LineMap& lines; // text line -> file line
    DecodeNotes notes;

    // `full` with its line end
    void add(std::uint32_t line, std::string_view full, bool parser_reads);
};

class Scanner {
  public:
    // `lines`: opened at the start of a block or of the file. `hold_lines`: a
    // block holds the text of its lines. `parser_text` (or null) gets the
    // lines that the parser reads: those of a held block when it ends.
    // `limit`: at most `kBlockLimit`; smaller for tests of a block over it.
    Scanner(Lines& lines, const FileFacts& facts, bool hold_lines,
            ParserText* parser_text = nullptr, std::size_t limit = kBlockLimit);

    // The next block, valid until the next call. Null after the last one, and
    // when the read failed (`lines.error()`).
    const BlockBuf* next();

  private:
    void record();
    void rc_line();
    void inside(Role role);
    void outside();
    void overflow();
    const BlockBuf* end_block();
    void give(std::uint32_t line, std::string_view full, Role role);
    void give_held();

    Lines& lines_;
    const FileFacts& facts_;
    const bool hold_lines_;
    ParserText* const parser_text_;
    const std::size_t limit_;
    BlockEdges edges_;
    // The last line read. `again_`: it ended a block, and is still to be taken.
    Line line_;
    Kind kind_;
    Record record_;
    Edge edge_ = Edge::Outside;
    bool again_ = false;
    bool last_read_ = true; // the parser reads the last statement
    BlockBuf block_;        // when `in_block_`
    bool in_block_ = false;
    std::uint32_t next_ = 0; // the index of the next block, from 0
};

} // namespace spice::dspf
