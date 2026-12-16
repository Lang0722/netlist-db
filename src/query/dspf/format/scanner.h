// The second pass over a file, a block at a time: each `*|NET` block is held
// until it ends (edges.h), classified (classify.h), given to a `Sink` and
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
#include <vector>

#include "query/dspf/format/block.h"
#include "query/dspf/format/classify.h"
#include "query/dspf/format/edges.h"
#include "query/dspf/format/facts.h"
#include "query/dspf/format/lines.h"

namespace spice::query::dspf {

// The most bytes of one block held to classify it; its offsets fit 32 bits.
constexpr std::size_t kBlockLimit = std::size_t{256} << 20;

// `Scanner::run` to the end of the file
constexpr std::uint32_t kNoLastBlock = UINT32_MAX;

// Gets, in file order, the lines (if it reads the text) and each block after
// its lines: a held block gives its lines when it ends, an unchecked one as
// they come.
class Sink {
  public:
    virtual ~Sink() = default;

    virtual bool reads_text() const { return false; }
    virtual void block(const ReadBlock& block) = 0;
    // `full` with its line end. Only when `reads_text`.
    virtual void line(std::uint32_t /*line*/, std::string_view /*full*/, bool /*parser_reads*/) {}
    // The scan stops after the last block given
    virtual bool done() const { return false; }
};

class Scanner {
  public:
    // `limit`: at most `kBlockLimit`; smaller for tests of a block over it
    Scanner(const FileFacts& facts, Sink& sink, std::size_t limit = kBlockLimit);

    // `lines` opened at the start of the block `first`; reads to the end of
    // the block `last`. False when the read failed (`lines.error()`).
    bool run(Lines& lines, std::uint32_t first = 0, std::uint32_t last = kNoLastBlock);

  private:
    enum class Role : std::uint8_t {
        Trivia,    // a comment, a record, a blank or `$` line: read as the statement before it
        Plus,      // a `+` line: read as the statement before it
        Statement, // a statement that the parser reads
        Parasitic, // a parasitic R or C line: left out
        Other,     // a line outside the blocks that is no statement and no `+` line: read
    };

    bool line(const Line& line);
    void record(const Line& line, const Record& record);
    void rc_line(const Line& line, const Kind& kind);
    void inside(const Line& line, Held held);
    void outside(const Line& line, const Kind& kind);
    void overflow();
    bool end_block();
    void give(std::uint32_t line, std::string_view full, Role role);
    void give_held();

    const FileFacts& facts_;
    Sink& sink_;
    const bool text_; // the sink reads the text
    const std::size_t limit_;
    BlockEdges edges_;
    bool last_read_ = true; // the parser reads the last statement
    BlockBuf block_;        // when `in_block_`
    bool in_block_ = false;
    std::uint32_t next_ = 0; // the index of the next block
    std::uint32_t last_ = kNoLastBlock;
    std::vector<Pin> pins_; // of the R and C lines of the last block
    BlockNodes nodes_;
};

} // namespace spice::query::dspf
