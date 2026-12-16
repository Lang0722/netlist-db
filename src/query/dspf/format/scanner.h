// The second pass over a file: its blocks one at a time (`Scanner`). Each
// `*|NET` block is held in a buffer until it ends (edges.h says where),
// classified (classify.h), handed to a `Sink`, and dropped. A block over
// the limit is not held: its R and C lines are counted as they come,
// without the connectivity check, and so are its records from then on. So
// what a block holds is bounded by the limit plus one line, whatever it
// holds.
//
// A sink that reads the text gets, for each line of the file, whether the
// parser reads it: every line but the parasitic R and C lines with their
// `+` lines, and the comment and record lines that follow a line it does
// not read (a comment between a device and its `+` line is read). Line 1
// is always read (it can be the title line).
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

// The most bytes of one block that are held to classify it. The offsets
// of a block (under the limit plus one line) fit 32 bits.
constexpr std::size_t kBlockLimit = std::size_t{256} << 20;

// "The scan goes on to the end of the file" (`Scanner::run`)
constexpr std::uint32_t kNoLastBlock = UINT32_MAX;

// What a `Scanner` gives, in file order: the lines of the file (to a sink
// that reads the text), and each block once it ends, after the lines of
// the block: a held block gives its lines when it ends (they are read by
// the parser or left out by its classification), an unchecked one as they
// come.
class Sink {
  public:
    virtual ~Sink() = default;

    // Whether the sink reads the lines (the text that the parser reads)
    virtual bool reads_text() const { return false; }
    // A finished block
    virtual void block(const ReadBlock& block) = 0;
    // The line `line` of the file (`full`, with its line end), which the
    // parser reads (`parser_reads`) or which is left out. Only for a sink
    // that reads the text.
    virtual void line(std::uint32_t /*line*/, std::string_view /*full*/, bool /*parser_reads*/) {}
    // The sink needs no more blocks: the scan stops after the block that
    // it got last.
    virtual bool done() const { return false; }
};

// The state of a pass over the blocks of a file
class Scanner {
  public:
    // A scan of a file whose facts are `facts`, for `sink`. `limit`: the
    // most bytes of one block that are held, at most `kBlockLimit` (a
    // smaller one is for the tests of a block over the limit).
    Scanner(const FileFacts& facts, Sink& sink, std::size_t limit = kBlockLimit);

    // Reads `lines`, opened at the start of the block `first` (by its
    // index in the file), up to the end of the block `last`, or to the
    // end of the file. False when the read failed (`lines.error()`).
    bool run(Lines& lines, std::uint32_t first = 0, std::uint32_t last = kNoLastBlock);

  private:
    // What a line given to the text of the parser is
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
    BlockBuf block_;        // the block being read, when `in_block_`
    bool in_block_ = false;
    std::uint32_t next_ = 0; // the index of the next block
    std::uint32_t last_ = kNoLastBlock;
    std::vector<Pin> pins_; // the pins of the R and C lines of the last block
    BlockNodes nodes_;
};

} // namespace spice::query::dspf
