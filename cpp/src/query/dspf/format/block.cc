#include "query/dspf/format/block.h"

namespace spice::query::dspf {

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

void BlockBuf::begin(std::uint32_t block, std::string_view net, bool has_cap, double cap,
                     LineStart at) {
    index = block;
    name.assign(net);
    has_total_cap = has_cap;
    total_cap = cap;
    start = at;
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

std::uint32_t BlockBuf::add_rc(RcLine line, const RcWords& words) {
    line.name = write(words.name);
    line.nodes[0] = nodes_.intern(words.nodes[0]);
    line.nodes[1] = nodes_.intern(words.nodes[1]);
    rc.push_back(line);
    return static_cast<std::uint32_t>(rc.size() - 1);
}

void BlockBuf::hold(std::uint32_t line, std::string_view full, Held held) {
    const std::size_t at = text_.size();
    text_.append(full);
    if (held.type == Held::Type::Rc) rc[held.rc].held_at = static_cast<std::uint32_t>(lines.size());
    lines.push_back({line, held, text_at(at, text_.size())});
}

void BlockBuf::count_record_past_limit() {
    if (records_past_limit != UINT32_MAX) ++records_past_limit;
}

std::string_view BlockBuf::written(TextAt at) const {
    return std::string_view(written_).substr(at.start, at.end - at.start);
}

std::string_view BlockBuf::held_text(const HeldLine& line) const {
    return std::string_view(text_).substr(line.text.start, line.text.end - line.text.start);
}

bool BlockBuf::statement(std::size_t k, std::string_view& text) const {
    if (k >= rc.size() || rc[k].held_at == RcLine::kNotHeld) return false;
    const std::size_t first = rc[k].held_at;
    std::size_t last = first;
    for (std::size_t i = first + 1; i < lines.size(); ++i) {
        const Held::Type type = lines[i].held.type;
        if (type == Held::Type::Statement || type == Held::Type::Rc) break;
        if (type == Held::Type::Plus) last = i;
    }
    const std::uint32_t start_at = lines[first].text.start;
    text = std::string_view(text_).substr(start_at, lines[last].text.end - start_at);
    return true;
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

RcSums ReadBlock::sums() const {
    RcSums sums = buf.tally.sums;
    for (std::size_t k = 0; k < buf.rc.size(); ++k) {
        const RcLine& line = buf.rc[k];
        if (pins[k] != Pin::None) sums.add(line.letter, line.has_value, line.value);
    }
    return sums;
}

} // namespace spice::query::dspf
