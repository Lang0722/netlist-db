// One `*|NET` block while the scanner reads it (`BlockBuf`): its records,
// its R and C lines, and, for a sink that reads the text, its lines; and
// the sums of its parasitic lines (`Sum`).
//
// The names of the nodes of a block are interned in the block: a node is
// a Sym of the block, so two spellings of a name are one node, and the
// classification (classify.h) compares numbers.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/dspf/format/edges.h"
#include "query/dspf/format/lines.h"
#include "query/dspf/format/syntax.h"
#include "query/interner.h"

namespace spice::query::dspf {

class BlockNodes;

// A range of the texts that a block holds. They are under the block limit
// (`kBlockLimit` in scanner.h, 256 MiB) plus one line: the offsets fit 32
// bits.
struct TextAt {
    std::uint32_t start = 0;
    std::uint32_t end = 0;
};

// A `*|P`, `*|I` or `*|S` record of a block: the node that it names first
struct NodeName {
    NodeRecord kind = NodeRecord::P;
    Sym node;
};

// A `*|I` record: the instance path and the pin, as written
struct InstPin {
    TextAt instance;
    TextAt pin;
};

// An R or C line of a block with two nodes
struct RcLine {
    static constexpr std::uint32_t kNotHeld = UINT32_MAX;

    std::uint32_t line = 0;
    RcLetter letter = RcLetter::R;
    bool has_value = false; // its value reads as one number
    double value = 0;
    TextAt name; // the element name, as written
    Sym nodes[2];
    // The definition that holds it: valid in a scan from the start of the
    // file (the load). A read again starts at a block, after the `.SUBCKT`
    // lines before it, and gives `kTopLevelLines` there: no read again
    // reads it.
    DefLine def_line = kTopLevelLines;
    // Its line in `BlockBuf::lines`, when the lines are held
    std::uint32_t held_at = kNotHeld;
};

// What a line of a block is, for the text that the parser reads
struct Held {
    enum class Type : std::uint8_t {
        Trivia,    // a comment, a record, a blank or `$` line
        Plus,      // a `+` line
        Statement, // a `.` line, or an R or C line with fewer than two nodes
        Rc,        // the R or C line `rc` of the block (`BlockBuf::rc`)
    };
    Type type = Type::Trivia;
    std::uint32_t rc = 0;
};

// One line of a block held for the text that the parser reads
struct HeldLine {
    std::uint32_t line = 0;
    Held held;
    TextAt text; // the line with its line end
};

// The count and the sum of the values of the parasitic R (or C) lines of
// a block
struct Sum {
    std::uint64_t count = 0;
    // The sum of the values read as numbers; `unread` values were not (a
    // parameter name, a value on a `+` line)
    double sum = 0;
    std::uint64_t unread = 0;

    void add(bool has_value, double value);
};

// The sums of the parasitic R and C lines of a block
struct RcSums {
    Sum r;
    Sum c;

    // Adds a parasitic line of letter `letter`.
    void add(RcLetter letter, bool has_value, double value);
};

// The parasitic lines of a block that were counted as they came (past the
// block limit), not held
struct Tally {
    RcSums sums;
    DefLine def_line = kNoDefLine; // the definition of the first one
};

// Which nodes of an R or C line of a block are nodes of the block
enum class Pin : std::uint8_t {
    None, // the line is a device, not a parasitic
    First,
    Second,
    Both, // a resistor
};

// Whether the node `k` (0 or 1) of a line with the pin `pin` is a node of
// the block
inline bool pin_holds(Pin pin, std::size_t k) {
    return pin == Pin::Both || (pin == Pin::First && k == 0) || (pin == Pin::Second && k == 1);
}

// One `*|NET` block while it is read
class BlockBuf {
  public:
    std::uint32_t index = 0; // in the file
    std::string name;        // the net, as written
    bool has_total_cap = false;
    double total_cap = 0;
    LineStart start;        // where its `*|NET` line starts
    std::uint32_t pins = 0; // the `*|P` and `*|I` records (all of them, held or not)
    // The record of the net (its name), then those of the block that came
    // before it was over the limit
    std::vector<NodeName> records;
    std::vector<InstPin> inst_pins;
    std::vector<RcLine> rc;
    // The block was over the limit: its R and C lines were counted with
    // no connectivity check, in `tally`, and not held, and its records
    // from then on were counted, in `records_past_limit`, and not held.
    bool unchecked = false;
    Tally tally;
    std::uint32_t records_past_limit = 0;
    std::vector<HeldLine> lines;

    // Starts the block `index`, of the net `name` at `start`, in this
    // buffer.
    void begin(std::uint32_t index, std::string_view name, bool has_total_cap, double total_cap,
               LineStart start);

    // Adds a `*|P`, `*|I` or `*|S` record of kind `kind` whose first name
    // is `node`.
    void add_record(NodeRecord kind, std::string_view node);
    // Adds the instance path and the pin of a `*|I` record, as written.
    void add_inst_pin(std::string_view instance, std::string_view pin);
    // Adds an R or C line, and gives its index in `rc`.
    std::uint32_t add_rc(RcLine line, const RcWords& words);
    // Holds the line `line` (`full`, with its line end) as `held`; an R
    // or C line notes where it is held.
    void hold(std::uint32_t line, std::string_view full, Held held);
    // Counts a record that came once the block was over the limit.
    void count_record_past_limit();

    // The net of the block, and the number of its nodes: they are the
    // Syms from 0
    Sym own() const { return records[0].node; }
    std::size_t nodes() const { return nodes_.size(); }
    // The name of a node, in its first spelling in the block
    std::string_view node_name(Sym node) const { return nodes_.name(node); }
    // Sets `node` to the node named `name`, when the block has it
    bool find_node(std::string_view name, Sym& node) const { return nodes_.find(name, node); }
    // The element name of an R or C line, and the instance path and the
    // pin of a `*|I` record, as written
    std::string_view written(TextAt at) const;
    // The text of a held line, with its line end
    std::string_view held_text(const HeldLine& line) const;

    // Sets `text` to the statement of the R or C line `k` as the file
    // writes it: its line, and its `+` lines with the comment lines
    // between them (with their line ends). False when the lines were not
    // held (a sink that reads no text, or an unchecked block).
    //
    // The cost: the line is found where `hold` noted it, and the scan
    // looks at the lines of the statement and at the comment lines after
    // it up to the next statement, so a read of every statement of a
    // block looks at each held line at most twice.
    bool statement(std::size_t k, std::string_view& text) const;

    // The bytes held
    std::size_t held_bytes() const;
    // Drops the R and C lines and the held lines (the block goes on
    // unchecked: only the records held so far stay, with their names).
    void drop_lines();

  private:
    TextAt write(std::string_view text);

    Interner nodes_;      // the names of the nodes
    std::string written_; // the element names and the names of the `*|I` records
    std::string text_;    // the held lines
};

// A finished block, as a sink gets it
struct ReadBlock {
    const BlockBuf& buf;
    // The pin of each R and C line held, by `buf.rc`
    const std::vector<Pin>& pins;
    // The nodes of the block; null for an unchecked block
    BlockNodes* nodes = nullptr;

    // The sums of the block: of its parasitic lines held, and of those
    // counted past the limit
    RcSums sums() const;
};

} // namespace spice::query::dspf
