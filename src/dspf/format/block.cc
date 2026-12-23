#include "dspf/format/block.h"

namespace spice::dspf {

namespace {

// The bytes that the table of names keeps for a name besides its text:
// its end, and at most 16/7 slots of 8 bytes (right after the table
// grew).
constexpr std::size_t kNameBytes = 24;

TextAt text_at(std::size_t start, std::size_t end) {
    return {static_cast<std::uint32_t>(start), static_cast<std::uint32_t>(end)};
}

} // namespace

void Sum::add(bool has_value, double value) {
    ++count;
    if (has_value) {
        sum += value;
    } else {
        ++unread;
    }
}

void RcSums::add(RcLetter letter, bool has_value, double value) {
    (letter == RcLetter::R ? r : c).add(has_value, value);
}

void Tally::add(const RcLine& line) {
    sums.add(line.letter, line.has_value, line.value);
    if (def_line == kNoDefLine) def_line = line.def_line;
}

void BlockBuf::begin(std::uint32_t block, std::string_view net, bool has_cap, double cap,
                     LineStart at, DefLine def) {
    index = block;
    name.assign(net);
    has_total_cap = has_cap;
    total_cap = cap;
    start = at;
    def_line = def;
    pins = 0;
    records.clear();
    inst_pins.clear();
    rc.clear();
    unchecked = false;
    tally = Tally{};
    records_past_limit = 0;
    lines.clear();
    nodes_.clear();
    written_.clear();
    text_.clear();
    add_record(NodeRecord::P, net);
}

TextAt BlockBuf::write(std::string_view text) {
    const std::size_t at = written_.size();
    written_.append(text);
    return text_at(at, written_.size());
}

void BlockBuf::add_record(NodeRecord kind, std::string_view node) {
    records.push_back({kind, nodes_.intern(node)});
}

void BlockBuf::add_inst_pin(std::string_view instance, std::string_view pin) {
    const TextAt instance_at = write(instance);
    inst_pins.push_back({instance_at, write(pin)});
}

void BlockBuf::add_rc(RcLine line, const RcWords& words) {
    line.nodes[0] = nodes_.intern(words.nodes[0]);
    line.nodes[1] = nodes_.intern(words.nodes[1]);
    line.held_at = static_cast<std::uint32_t>(lines.size());
    rc.push_back(line);
}

void BlockBuf::hold(std::uint32_t line, std::string_view full, Role role) {
    const std::size_t at = text_.size();
    text_.append(full);
    lines.push_back({line, role, text_at(at, text_.size())});
}

void BlockBuf::count_record_past_limit() {
    if (records_past_limit != UINT32_MAX) ++records_past_limit;
}

std::string_view BlockBuf::written(TextAt at) const {
    return std::string_view(written_).substr(at.start, at.end - at.start);
}

std::string_view BlockBuf::statement(const RcLine& line) const {
    std::size_t last = line.held_at;
    for (std::size_t i = last + 1; i < lines.size(); ++i) {
        if (lines[i].role == Role::Statement || lines[i].role == Role::Parasitic) break;
        if (lines[i].role == Role::Plus) last = i;
    }
    const std::uint32_t start_at = lines[line.held_at].text.start;
    return std::string_view(text_).substr(start_at, lines[last].text.end - start_at);
}

std::size_t BlockBuf::held_bytes() const {
    return nodes_.text_bytes() + kNameBytes * nodes_.size() + written_.size() + text_.size() +
           sizeof(RcLine) * rc.size() + sizeof(HeldLine) * lines.size() +
           sizeof(NodeName) * records.size() + sizeof(InstPin) * inst_pins.size();
}

void BlockBuf::drop_lines() {
    rc.clear();
    lines.clear();
    text_.clear();
    // only the names of the records stay
    Interner kept_nodes;
    for (NodeName& record : records) record.node = kept_nodes.intern(nodes_.name(record.node));
    nodes_ = std::move(kept_nodes);
    std::string kept;
    auto keep = [&](TextAt& at) {
        const std::size_t start_at = kept.size();
        kept.append(written(at));
        at = text_at(start_at, kept.size());
    };
    for (InstPin& p : inst_pins) {
        keep(p.instance);
        keep(p.pin);
    }
    written_ = std::move(kept);
}

RcSums BlockBuf::sums() const {
    RcSums sums = tally.sums;
    for (const RcLine& line : rc) {
        if (line.pin != Pin::None) sums.add(line.letter, line.has_value, line.value);
    }
    return sums;
}

} // namespace spice::dspf
