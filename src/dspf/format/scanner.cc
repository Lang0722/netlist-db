#include "dspf/format/scanner.h"

#include <algorithm>
#include <string>

namespace spice::dspf {

Scanner::Scanner(const FileFacts& facts, Sink& sink, std::size_t limit)
    : facts_(facts), sink_(sink), text_(sink.reads_text()), limit_(std::min(limit, kBlockLimit)) {}

bool Scanner::run(Lines& lines, std::uint32_t first, std::uint32_t last) {
    next_ = first;
    last_ = last;
    Line read;
    while (lines.next(read)) {
        if (!line(read)) return true;
    }
    if (!lines.error().empty()) return false;
    // at the end of the file the scan stops after the last block
    end_block();
    return true;
}

// False when the scan stops
bool Scanner::line(const Line& line) {
    const Kind kind = kind_of(line.body);
    Record rec;
    switch (edges_.line(line.number, kind, rec)) {
    case Edge::Start:
        if (!end_block()) return false;
        block_.begin(next_, rec.name, rec.has_total_cap, rec.total_cap, line.start);
        ++next_;
        in_block_ = true;
        inside(line, Held{});
        break;
    case Edge::Inside:
        switch (kind.type) {
        case Kind::Type::Record: record(line, rec); break;
        case Kind::Type::Element: rc_line(line, kind); break; // (another element ends the block)
        case Kind::Type::Plus: inside(line, Held{Held::Type::Plus, 0}); break;
        case Kind::Type::Dot: inside(line, Held{Held::Type::Statement, 0}); break;
        case Kind::Type::Blank:
        case Kind::Type::Comment:
        case Kind::Type::Dollar: inside(line, Held{}); break;
        }
        break;
    case Edge::End:
        if (!end_block()) return false;
        outside(line, kind);
        break;
    case Edge::Outside: outside(line, kind); break;
    }
    return true;
}

// Past the limit, a record is counted, not held.
void Scanner::record(const Line& line, const Record& record) {
    if (record.type == Record::Type::Node) {
        if (record.node != NodeRecord::S && block_.pins != UINT32_MAX) ++block_.pins;
        if (block_.unchecked) {
            block_.count_record_past_limit();
        } else {
            std::string_view node;
            if (record_node(record.rest, node)) block_.add_record(record.node, node);
            std::string_view instance;
            std::string_view pin;
            if (record.node == NodeRecord::I &&
                inst_pin(record.rest, facts_.chars.delimiter, instance, pin)) {
                block_.add_inst_pin(instance, pin);
            }
        }
    }
    inside(line, Held{});
}

void Scanner::rc_line(const Line& line, const Kind& kind) {
    RcWords words;
    if (!read_rc_words(kind.text, words)) {
        inside(line, Held{Held::Type::Statement, 0});
        return;
    }
    RcLine rc;
    rc.line = line.number;
    rc.letter = kind.rc_letter();
    rc.def_line = edges_.def_line();
    if (block_.unchecked) {
        // past the limit: counted now, not held
        const Pin pin =
            unchecked_pin(rc.letter, words.nodes, block_.node_name(block_.own()), facts_.nets);
        if (pin != Pin::None) {
            rc.has_value = rc_value(words, rc.letter, rc.value);
            block_.tally.sums.add(rc.letter, rc.has_value, rc.value);
            if (block_.tally.def_line == kNoDefLine) block_.tally.def_line = rc.def_line;
        }
        if (text_) {
            give(line.number, line.full, pin != Pin::None ? Role::Parasitic : Role::Statement);
        }
        return;
    }
    rc.has_value = rc_value(words, rc.letter, rc.value);
    if (text_) {
        const std::string_view word[3] = {words.name, words.nodes[0], words.nodes[1]};
        for (std::size_t k = 0; k < 3; ++k) {
            const auto start = static_cast<std::uint32_t>(word[k].data() - line.body.data());
            rc.words[k] = {start, start + static_cast<std::uint32_t>(word[k].size())};
        }
    }
    inside(line, Held{Held::Type::Rc, block_.add_rc(rc, words)});
}

// Held, or for an unchecked block given to the sink now
void Scanner::inside(const Line& line, Held held) {
    if (block_.unchecked) {
        if (!text_) return;
        Role role = Role::Statement;
        if (held.type == Held::Type::Trivia) role = Role::Trivia;
        if (held.type == Held::Type::Plus) role = Role::Plus;
        give(line.number, line.full, role);
        return;
    }
    if (text_) block_.hold(line.number, line.full, held);
    if (block_.held_bytes() > limit_) overflow();
}

// The parser reads it, but for a `+` line of a statement it does not read
void Scanner::outside(const Line& line, const Kind& kind) {
    if (!text_) return;
    Role role = Role::Other;
    if (kind.type == Kind::Type::Plus) role = Role::Plus;
    if (kind.is_statement()) role = Role::Statement;
    give(line.number, line.full, role);
}

// The block is over the limit: its R and C lines are counted unchecked, its
// lines so far go to the sink, its records so far stay and later ones are
// counted.
void Scanner::overflow() {
    block_.unchecked = true;
    const std::string_view own = block_.node_name(block_.own());
    pins_.clear();
    for (const RcLine& line : block_.rc) {
        const std::string_view nodes[2] = {block_.node_name(line.nodes[0]),
                                           block_.node_name(line.nodes[1])};
        const Pin pin = unchecked_pin(line.letter, nodes, own, facts_.nets);
        if (pin != Pin::None) {
            block_.tally.sums.add(line.letter, line.has_value, line.value);
            if (block_.tally.def_line == kNoDefLine) block_.tally.def_line = line.def_line;
        }
        pins_.push_back(pin);
    }
    if (text_) give_held();
    // the lines are counted: only the records stay
    block_.drop_lines();
    pins_.clear();
}

// Classifies the block, gives its lines and then itself to the sink. False
// when the scan stops after it.
bool Scanner::end_block() {
    if (!in_block_) return true;
    in_block_ = false;
    if (block_.unchecked) {
        pins_.clear();
        sink_.block(ReadBlock{block_, pins_, nullptr});
    } else {
        classify(block_, facts_.nets, facts_.chars.delimiter, pins_, nodes_);
        if (text_) give_held();
        sink_.block(ReadBlock{block_, pins_, &nodes_});
    }
    const bool last = last_ != kNoLastBlock && block_.index >= last_;
    return !last && !sink_.done();
}

void Scanner::give(std::uint32_t line, std::string_view full, Role role) {
    bool read = true;
    switch (role) {
    case Role::Trivia:
    case Role::Plus: read = last_read_; break;
    case Role::Statement: last_read_ = true; break;
    case Role::Parasitic:
        last_read_ = false;
        read = false;
        break;
    case Role::Other: break;
    }
    sink_.line(line, full, read || line == 1);
}

// An R or C line is a parasitic when `pins_` gives it a pin
void Scanner::give_held() {
    for (const HeldLine& held : block_.lines) {
        Role role = Role::Statement;
        switch (held.held.type) {
        case Held::Type::Trivia: role = Role::Trivia; break;
        case Held::Type::Plus: role = Role::Plus; break;
        case Held::Type::Statement: break;
        case Held::Type::Rc:
            if (pins_[held.held.rc] != Pin::None) role = Role::Parasitic;
            break;
        }
        give(held.line, block_.held_text(held), role);
    }
}

} // namespace spice::dspf
