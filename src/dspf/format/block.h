// One `*|NET` block while the scanner reads it. Node names are interned in
// the block, so a node is a Sym of the block and classify.h compares
// numbers.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "dspf/format/edges.h"
#include "dspf/format/lines.h"
#include "dspf/format/syntax.h"
#include "text/interner.h"

namespace spice::dspf {

class BlockNodes;

// A range of the texts that a block holds: under `kBlockLimit` plus one
// line, so 32 bits fit.
struct TextAt {
    std::uint32_t start = 0;
    std::uint32_t end = 0;
};

struct NodeName {
    NodeRecord kind = NodeRecord::P;
    Sym node; // the first that the record names
};

// As written
struct InstPin {
    TextAt instance;
    TextAt pin;
};

struct RcLine {
    static constexpr std::uint32_t kNotHeld = UINT32_MAX;

    std::uint32_t line = 0;
    RcLetter letter = RcLetter::R;
    bool has_value = false; // its value reads as one number
    double value = 0;
    Sym nodes[2];
    // Its name and its nodes in its line, from the start of the line; only
    // when the sink reads the text (`BlockBuf::word`)
    TextAt words[3];
    // Valid only in a scan from the start of the file (the load)
    DefLine def_line = kTopLevelLines;
    std::uint32_t held_at = kNotHeld; // in `BlockBuf::lines`
};

struct Held {
    enum class Type : std::uint8_t {
        Trivia,    // a comment, a record, a blank or `$` line
        Plus,      // a `+` line
        Statement, // a `.` line, or an R or C line with fewer than two nodes
        Rc,        // `BlockBuf::rc[rc]`
    };
    Type type = Type::Trivia;
    std::uint32_t rc = 0;
};

struct HeldLine {
    std::uint32_t line = 0;
    Held held;
    TextAt text; // the line with its line end
};

// Of the parasitic R (or C) lines of a block
struct Sum {
    std::uint64_t count = 0;
    double sum = 0;           // of the values read as numbers
    std::uint64_t unread = 0; // a parameter name, a value on a `+` line

    void add(bool has_value, double value);
};

struct RcSums {
    Sum r;
    Sum c;

    void add(RcLetter letter, bool has_value, double value);
};

// The parasitic lines counted as they came, past the block limit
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
    LineStart start;        // of its `*|NET` line
    std::uint32_t pins = 0; // all the `*|P` and `*|I` records, held or not
    // The net's own record first, then those that came before the limit
    std::vector<NodeName> records;
    std::vector<InstPin> inst_pins;
    std::vector<RcLine> rc;
    // Over the limit: the R and C lines from then on are only counted, in
    // `tally`, and the records in `records_past_limit`.
    bool unchecked = false;
    Tally tally;
    std::uint32_t records_past_limit = 0;
    std::vector<HeldLine> lines;

    void begin(std::uint32_t index, std::string_view name, bool has_total_cap, double total_cap,
               LineStart start);

    void add_record(NodeRecord kind, std::string_view node);
    void add_inst_pin(std::string_view instance, std::string_view pin);
    // Returns its index in `rc`
    std::uint32_t add_rc(RcLine line, const RcWords& words);
    // `full` with its line end; an R or C line notes where it is held.
    void hold(std::uint32_t line, std::string_view full, Held held);
    void count_record_past_limit();

    // The nodes are the Syms from 0; the net's own is one of them
    Sym own() const { return records[0].node; }
    std::size_t nodes() const { return nodes_.size(); }
    // In its first spelling in the block
    std::string_view node_name(Sym node) const { return nodes_.name(node); }
    bool find_node(std::string_view name, Sym& node) const { return nodes_.find(name, node); }
    std::string_view written(TextAt at) const;
    // Word `k` of an R or C line as its line writes it: 0 its name, 1 and 2
    // its nodes. Only when the sink reads the text.
    std::string_view word(const RcLine& line, std::size_t k) const {
        const TextAt at = line.words[k];
        return held_text(lines[line.held_at]).substr(at.start, at.end - at.start);
    }
    // With its line end
    std::string_view held_text(const HeldLine& line) const {
        return std::string_view(text_).substr(line.text.start, line.text.end - line.text.start);
    }

    // The statement of line `k` as the file writes it: its line and its `+`
    // lines, with the comment lines between them. False when the lines were
    // not held. A read of every statement looks at each held line at most
    // twice.
    bool statement(std::size_t k, std::string_view& text) const;

    std::size_t held_bytes() const;
    // The block goes on unchecked: only the records held so far stay.
    void drop_lines();

  private:
    TextAt write(std::string_view text);

    Interner nodes_;
    std::string written_; // `*|I` names
    std::string text_;    // the held lines
};

// A finished block, as a sink gets it
struct ReadBlock {
    const BlockBuf& buf;
    const std::vector<Pin>& pins; // by `buf.rc`
    BlockNodes* nodes = nullptr;  // null for an unchecked block

    // Held lines and those counted past the limit
    RcSums sums() const;
};

} // namespace spice::dspf
