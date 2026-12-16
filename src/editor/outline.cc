#include "editor/outline.h"

#include <algorithm>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "text/chars.h"

namespace spice::editor {

namespace {

using std::string_view;

// Where the line of `text` that holds byte `offset` starts and ends
// (before its line break)
spice_span line_at(string_view text, std::size_t offset) {
    std::size_t before = offset == 0 ? string_view::npos : text.rfind('\n', offset - 1);
    std::size_t start = before == string_view::npos ? 0 : before + 1;
    std::size_t end = std::min(text.find('\n', offset), text.size());
    return {start, end - start};
}

// The end of the statement of `text` whose first line ends at byte
// `line_end`: the end of its last `+` line. The blank lines and the
// comment lines between `+` lines are passed over.
std::size_t statement_end(string_view text, std::size_t line_end) {
    std::size_t end = line_end;
    std::size_t at = line_end; // (the line break before the next line)
    while (at < text.size()) {
        std::size_t start = at + 1;
        std::size_t stop = std::min(text.find('\n', start), text.size());
        string_view line = trim_start(text.substr(start, stop - start));
        if (!line.empty() && line.front() == '+') {
            end = stop;
        } else if (!line.empty() && line.front() != '*' && line.front() != '$') {
            break;
        }
        at = stop;
    }
    return end;
}

// A statement that has an entry: its kind, its name, and the subckt of an
// `X` line or the model of a device
struct Named {
    spice_symbol_kind kind = SPICE_SYMBOL_DEVICE;
    Span name;
    Span detail = Span::none();
};

class Outline {
  public:
    Outline(const Deck& deck, Document& document) : deck_(deck), document_(document) {}

    void read();

  private:
    void level(const Scope& scope, std::uint32_t depth);
    void subckt(const Subckt& subckt, std::uint32_t depth);
    spice_symbol entry(const Named& named, std::uint32_t depth) const;

    const Deck& deck_;
    Document& document_;
    std::uint32_t file_ = 0; // the file that is read
    // The definition of each subckt of that file, by where its name starts
    std::unordered_map<std::size_t, std::uint32_t> subckt_defs_;
    // The entries that are no subckt, still to give
    std::size_t budget_ = kMaxOutlineElements;
};

// The entries of a file stand together, in the order of the files.
void Outline::read() {
    std::vector<std::uint32_t> tops = deck_.top_files;
    std::sort(tops.begin(), tops.end());
    tops.erase(std::unique(tops.begin(), tops.end()), tops.end());
    for (std::uint32_t top : tops) {
        file_ = top;
        subckt_defs_.clear();
        for (std::uint32_t def = 0; def < document_.defs.size(); ++def) {
            const spice_def& d = document_.defs[def];
            if (d.file == top && d.kind == SPICE_DEF_SUBCKT) subckt_defs_[d.name.start] = def;
        }
        level(deck_.files[top]->root, 0);
    }
}

// The statement of `record` of `scope`, when it has an entry that is no
// subckt.
bool named_of(const Scope& scope, Record record, Named& named) {
    std::uint32_t at = record.index;
    auto device = [&](Span name, Span model = Span::none()) {
        named = {SPICE_SYMBOL_DEVICE, name, model};
        return true;
    };
    switch (record.kind) {
    case RecordKind::Model:
        named = {SPICE_SYMBOL_MODEL, scope.models[at].name};
        return true;
    case RecordKind::Param:
        named = {SPICE_SYMBOL_PARAM, scope.params[at].key};
        return true;
    case RecordKind::ParamFunction:
        named = {SPICE_SYMBOL_FUNC, scope.param_functions[at].name};
        return true;
    case RecordKind::SubcktCall:
        named = {SPICE_SYMBOL_INSTANCE, scope.subckt_calls[at].name,
                 scope.subckt_calls[at].subckt};
        return true;
    case RecordKind::Resistor: return device(scope.resistors[at].name, scope.resistors[at].model);
    case RecordKind::Capacitor:
        return device(scope.capacitors[at].name, scope.capacitors[at].model);
    case RecordKind::Inductor: return device(scope.inductors[at].name, scope.inductors[at].model);
    case RecordKind::Mosfet: return device(scope.mosfets[at].name, scope.mosfets[at].model);
    case RecordKind::Bjt: return device(scope.bjts[at].name, scope.bjts[at].model);
    case RecordKind::Diode: return device(scope.diodes[at].name, scope.diodes[at].model);
    case RecordKind::VoltageSource: return device(scope.voltage_sources[at].name);
    case RecordKind::CurrentSource: return device(scope.current_sources[at].name);
    case RecordKind::ControlledSource: return device(scope.controlled_sources[at].name);
    case RecordKind::MutualInductor: return device(scope.mutual_inductors[at].name);
    case RecordKind::OtherElement: return device(scope.other_elements[at].name);
    default: return false;
    }
}

// The entries of the statements of `scope`: its subckts, each with what
// it holds, then the others, both in the order of the text. The budget is
// spent in the order of the text. The files it includes have their own
// outline.
void Outline::level(const Scope& scope, std::uint32_t depth) {
    std::vector<spice_symbol> others;
    std::size_t dropped = 0;
    Named last;
    for (Record record : scope.order) {
        Named named;
        if (record.kind == RecordKind::Subckt) {
            subckt(scope.subckts[record.index], depth);
        } else if (!named_of(scope, record, named)) {
            continue;
        } else if (budget_ == 0) {
            ++dropped;
            last = named;
        } else {
            --budget_;
            others.push_back(entry(named, depth));
        }
    }
    if (dropped > 0) {
        // (the text of the last one left out stands for all of them)
        spice_symbol more = entry({SPICE_SYMBOL_MORE, last.name}, depth);
        more.of = static_cast<std::uint32_t>(std::min<std::size_t>(dropped, UINT32_MAX));
        others.push_back(more);
    }
    document_.symbols.insert(document_.symbols.end(), others.begin(), others.end());
}

void Outline::subckt(const Subckt& subckt, std::uint32_t depth) {
    spice_symbol found = entry({SPICE_SYMBOL_SUBCKT, subckt.name}, depth);
    found.range = span_of(subckt.text);
    auto def = subckt_defs_.find(subckt.name.start);
    if (def != subckt_defs_.end()) found.of = def->second;
    document_.symbols.push_back(found);
    level(subckt.body, depth + 1);
}

// The entry of `named`, whose text is the line of the name: for a model
// and an element, with the `+` lines of the statement (a parameter is
// one of several of its statement).
spice_symbol Outline::entry(const Named& named, std::uint32_t depth) const {
    string_view text = deck_.files[file_]->text;
    spice_span line = line_at(text, named.name.start);
    std::size_t end = line.start + line.len;
    bool one_of_several = named.kind == SPICE_SYMBOL_PARAM || named.kind == SPICE_SYMBOL_FUNC;
    if (!one_of_several) end = statement_end(text, end);
    std::size_t start = std::min(line.start, named.name.start);
    end = std::max(end, named.name.end());

    spice_symbol found = {};
    found.file = file_;
    found.depth = depth;
    found.kind = named.kind;
    found.of = SPICE_NONE;
    found.name = span_of(named.name);
    if (named.detail.is_set()) found.detail = span_of(named.detail);
    found.range = {start, end - start};
    return found;
}

} // namespace

void read_outline(const Deck& deck, Document& document) {
    Outline outline(deck, document);
    outline.read();
}

} // namespace spice::editor
