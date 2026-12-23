#include "dspf/format/scanner.h"

#include "dspf/format/classify.h"
#include <algorithm>

namespace spice::dspf {

void ParserText::add(std::uint32_t line, std::string_view full, bool parser_reads) {
    const bool noted = line == notes.first_non_utf8 || line == notes.first_lone_cr ||
                       line == notes.first_semicolon;
    if (!parser_reads && !noted) return;
    text.text += parser_reads ? full : "\n";
    lines.push(line);
    if (line == notes.first_non_utf8) text.first_non_utf8 = lines.lines();
    if (line == notes.first_lone_cr) text.lone_cr.push_back(lines.lines());
    if (line == notes.first_semicolon) text.semicolon.push_back(lines.lines());
}

Scanner::Scanner(Lines& lines, const FileFacts& facts, bool hold_lines, ParserText* parser_text,
                 std::size_t limit)
    : lines_(lines),
      facts_(facts),
      hold_lines_(hold_lines),
      parser_text_(parser_text),
      limit_(std::min(limit, kBlockLimit)) {}

const BlockBuf* Scanner::next() {
    while (again_ || lines_.next(line_)) {
        if (!again_) {
            kind_ = kind_of(line_.body);
            edge_ = edges_.line(line_.number, kind_, record_);
            again_ = in_block_ && (edge_ == Edge::Start || edge_ == Edge::End);
            if (again_) return end_block();
        }
        again_ = false;
        switch (edge_) {
        case Edge::Start:
            block_.begin(next_++, record_.name, record_.has_total_cap, record_.total_cap,
                         line_.start, edges_.def_line());
            in_block_ = true;
            inside(Role::Trivia);
            break;
        case Edge::Inside:
            switch (kind_.type) {
            case Kind::Type::Record: record(); break;
            case Kind::Type::Element: rc_line(); break; // (another element ends the block)
            case Kind::Type::Plus: inside(Role::Plus); break;
            case Kind::Type::Dot: inside(Role::Statement); break;
            case Kind::Type::Blank:
            case Kind::Type::Comment:
            case Kind::Type::Dollar: inside(Role::Trivia); break;
            }
            break;
        case Edge::End:
        case Edge::Outside: outside(); break;
        }
    }
    return in_block_ && lines_.error().empty() ? end_block() : nullptr;
}

// Past the limit, a record is counted, not held.
void Scanner::record() {
    if (record_.type == Record::Type::Node) {
        if (record_.node != NodeRecord::S && block_.pins != UINT32_MAX) ++block_.pins;
        if (block_.unchecked) {
            block_.count_record_past_limit();
        } else {
            std::string_view node;
            if (record_node(record_.rest, node)) block_.add_record(record_.node, node);
            std::string_view instance;
            std::string_view pin;
            if (record_.node == NodeRecord::I &&
                inst_pin(record_.rest, facts_.chars.delimiter, instance, pin)) {
                block_.add_inst_pin(instance, pin);
            }
        }
    }
    inside(Role::Trivia);
}

void Scanner::rc_line() {
    RcWords words;
    if (!read_rc_words(kind_.text, words)) {
        inside(Role::Statement);
        return;
    }
    RcLine rc;
    rc.line = line_.number;
    rc.letter = kind_.rc_letter();
    rc.def_line = edges_.def_line();
    if (block_.unchecked) {
        // past the limit: counted now, not held
        rc.pin = unchecked_pin(rc.letter, words.nodes, block_.node_name(block_.own()), facts_.nets);
        if (rc.pin != Pin::None) {
            rc.has_value = rc_value(words, rc.letter, rc.value);
            block_.tally.add(rc);
        }
        inside(rc.pin != Pin::None ? Role::Parasitic : Role::Statement);
        return;
    }
    rc.has_value = rc_value(words, rc.letter, rc.value);
    if (hold_lines_) {
        const std::string_view word[3] = {words.name, words.nodes[0], words.nodes[1]};
        for (std::size_t k = 0; k < 3; ++k) {
            const auto start = static_cast<std::uint32_t>(word[k].data() - line_.body.data());
            rc.words[k] = {start, start + static_cast<std::uint32_t>(word[k].size())};
        }
    }
    block_.add_rc(rc, words);
    inside(Role::Statement); // or Parasitic: `give_held`
}

// Held, or for an unchecked block given now
void Scanner::inside(Role role) {
    if (block_.unchecked) return give(line_.number, line_.full, role);
    if (hold_lines_) block_.hold(line_.number, line_.full, role);
    if (block_.held_bytes() > limit_) overflow();
}

// The parser reads it, but for a `+` line of a statement it does not read
void Scanner::outside() {
    Role role = Role::Other;
    if (kind_.type == Kind::Type::Plus) role = Role::Plus;
    if (kind_.is_statement()) role = Role::Statement;
    give(line_.number, line_.full, role);
}

// The block is over the limit: its R and C lines are counted unchecked, its
// lines so far are given, its records so far stay and later ones are
// counted.
void Scanner::overflow() {
    block_.unchecked = true;
    const std::string_view own = block_.node_name(block_.own());
    for (RcLine& line : block_.rc) {
        const std::string_view nodes[2] = {block_.node_name(line.nodes[0]),
                                           block_.node_name(line.nodes[1])};
        line.pin = unchecked_pin(line.letter, nodes, own, facts_.nets);
        if (line.pin != Pin::None) block_.tally.add(line);
    }
    give_held();
    // the lines are counted: only the records stay
    block_.drop_lines();
}

const BlockBuf* Scanner::end_block() {
    in_block_ = false;
    if (!block_.unchecked) {
        classify(block_, facts_.nets, facts_.chars.delimiter);
        give_held();
    }
    return &block_;
}

void Scanner::give(std::uint32_t line, std::string_view full, Role role) {
    if (parser_text_ == nullptr) return;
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
    parser_text_->add(line, full, read || line == 1);
}

void Scanner::give_held() {
    if (parser_text_ == nullptr) return;
    for (const RcLine& rc : block_.rc) {
        if (rc.pin != Pin::None) block_.lines[rc.held_at].role = Role::Parasitic;
    }
    for (const HeldLine& held : block_.lines) give(held.line, block_.held_text(held), held.role);
}

} // namespace spice::dspf
