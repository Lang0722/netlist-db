// The outline of a document, from the parse tree of its top files.
#include "editor/outline.h"

#include <algorithm>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "scan/lines.h"
#include "text/chars.h"

namespace spice::editor {

namespace {

using std::string_view;

// The line that holds byte `offset`, without its line break.
ByteSpan line_at(string_view text, std::size_t offset) {
    std::size_t before = offset == 0 ? string_view::npos : text.rfind('\n', offset - 1);
    std::size_t start = before == string_view::npos ? 0 : before + 1;
    std::size_t end = std::min(text.find('\n', offset), text.size());
    return {start, end - start};
}

// A statement that has an entry.
struct Named {
    SymbolKind kind = SymbolKind::Device;
    Span name;
    // The subckt of an `X` line, the model of a device, or the word after the
    // nodes of an R, C or L line
    Span detail = Span::none();
};

class Outline {
  public:
    Outline(const Deck& deck, Document& document) : deck_(deck), document_(document) {}

    void read();

  private:
    void level(const Scope& scope, std::uint32_t parent);
    void subckt(const Subckt& subckt, std::uint32_t parent);
    OutlineEntry entry(const Named& named, std::uint32_t parent) const;
    std::string text(std::uint32_t file, Span span) const;
    // The names of the ports of the subckt of definition `def`, with a space
    // between them
    std::string ports(std::uint32_t def) const;

    const Deck& deck_;
    Document& document_;
    std::uint32_t file_ = 0; // the file being read
    // The definition of each subckt of that file, by where its name starts.
    std::unordered_map<std::size_t, std::uint32_t> subckt_defs_;
    // The entries that are not subckts, still to give.
    std::size_t budget_ = kMaxOutlineElements;
};

// The entries of a file stand together, the files in the order of their
// lines: the whole file, and each section in an entry of its own.
void Outline::read() {
    std::vector<std::uint32_t> tops = deck_.top_files;
    std::sort(tops.begin(), tops.end(), [&](std::uint32_t a, std::uint32_t b) {
        std::uint32_t line_a = deck_.files[a]->first_line;
        std::uint32_t line_b = deck_.files[b]->first_line;
        return line_a != line_b ? line_a < line_b : a < b;
    });
    tops.erase(std::unique(tops.begin(), tops.end()), tops.end());
    std::vector<OutlineEntry>& outline = document_.outline;
    for (std::uint32_t top : tops) {
        file_ = top;
        subckt_defs_.clear();
        for (std::uint32_t def = 0; def < document_.defs.size(); ++def) {
            const NameDef& d = document_.defs[def];
            if (d.file == top && d.kind == DefKind::Subckt) subckt_defs_[d.name.start] = def;
        }
        const SourceFile& file = *deck_.files[top];
        if (file.section.empty()) {
            level(file.root, kNone);
            continue;
        }
        OutlineEntry section;
        section.kind = SymbolKind::Section;
        section.file = top;
        section.name = "lib " + file.section;
        section.range = {0, file.text.size()};
        outline.push_back(section);
        std::size_t wrapper = outline.size() - 1;
        level(file.root, static_cast<std::uint32_t>(wrapper));
        // (a section with no entry has none)
        if (outline.size() == wrapper + 1) outline.pop_back();
    }
}

// False when the statement has no entry, or is a subckt.
bool named_of(const Scope& scope, Record record, Named& named) {
    std::uint32_t at = record.index;
    auto device = [&](Span name, Span model = Span::none()) {
        named = {SymbolKind::Device, name, model};
        return true;
    };
    // The word after the nodes: its model or its value (elab/rcl_line.h)
    auto passive = [&](const Passive& e) { return device(e.name, e.word.text()); };
    switch (record.kind) {
    case RecordKind::Model:
        named = {SymbolKind::Model, scope.models[at].name};
        return true;
    case RecordKind::Param:
        named = {SymbolKind::Param, scope.params[at].key};
        return true;
    case RecordKind::ParamFunction:
        named = {SymbolKind::Func, scope.param_functions[at].name};
        return true;
    case RecordKind::SubcktCall:
        named = {SymbolKind::Instance, scope.subckt_calls[at].name,
                 scope.subckt_calls[at].subckt};
        return true;
    case RecordKind::Resistor: return passive(scope.resistors[at]);
    case RecordKind::Capacitor: return passive(scope.capacitors[at]);
    case RecordKind::Inductor: return passive(scope.inductors[at]);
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

// Its subckts, each with what it holds, then the others, both in text
// order; the budget is spent in text order. Included files have their own
// outline.
void Outline::level(const Scope& scope, std::uint32_t parent) {
    std::vector<OutlineEntry> others;
    std::size_t dropped = 0;
    Named last;
    for (Record record : scope.order) {
        Named named;
        if (record.kind == RecordKind::Subckt) {
            subckt(scope.subckts[record.index], parent);
        } else if (!named_of(scope, record, named)) {
            continue;
        } else if (budget_ == 0) {
            ++dropped;
            last = named;
        } else {
            --budget_;
            others.push_back(entry(named, parent));
        }
    }
    if (dropped > 0) {
        // The places of the last one left out stand for all of them.
        OutlineEntry more = entry(last, parent);
        more.kind = SymbolKind::More;
        more.name = "\xE2\x80\xA6 " + std::to_string(dropped) + " more";
        more.detail.clear();
        others.push_back(more);
    }
    std::vector<OutlineEntry>& outline = document_.outline;
    outline.insert(outline.end(), others.begin(), others.end());
}

void Outline::subckt(const Subckt& subckt, std::uint32_t parent) {
    OutlineEntry found = entry({SymbolKind::Subckt, subckt.name}, parent);
    found.range = span_of(subckt.text);
    auto def = subckt_defs_.find(subckt.name.start);
    if (def != subckt_defs_.end()) found.detail = ports(def->second);
    document_.outline.push_back(found);
    level(subckt.body, static_cast<std::uint32_t>(document_.outline.size() - 1));
}

// Its range is the line of the name; for a model and an element, with the
// `+` lines of the statement (a parameter is one of several of its statement).
OutlineEntry Outline::entry(const Named& named, std::uint32_t parent) const {
    string_view file_text = deck_.files[file_]->text;
    ByteSpan line = line_at(file_text, named.name.start);
    std::size_t end = line.start + line.len;
    bool one_of_several = named.kind == SymbolKind::Param || named.kind == SymbolKind::Func;
    if (!one_of_several) end = statement_end(file_text, line.start);
    std::size_t start = std::min(line.start, named.name.start);
    end = std::max(end, named.name.end());

    OutlineEntry found;
    found.kind = named.kind;
    found.parent = parent;
    found.file = file_;
    found.name = text(file_, named.name);
    switch (named.kind) {
    case SymbolKind::Model: found.detail = "model"; break;
    case SymbolKind::Param: found.detail = "param"; break;
    case SymbolKind::Func: found.detail = "function"; break;
    default:
        if (named.detail.is_set()) found.detail = text(file_, named.detail);
        break;
    }
    found.range = {start, end - start};
    found.selection = span_of(named.name);
    return found;
}

std::string Outline::text(std::uint32_t file, Span span) const {
    return std::string(string_view(deck_.files[file]->text).substr(span.start, span.len));
}

std::string Outline::ports(std::uint32_t def) const {
    std::string names;
    const NameDef& subckt = document_.defs[def];
    for (std::uint32_t port = def + 1; port <= def + subckt.ports; ++port) {
        const NameDef& d = document_.defs[port];
        if (!names.empty()) names.push_back(' ');
        names += string_view(deck_.files[d.file]->text).substr(d.name.start, d.name.len);
    }
    return names;
}

} // namespace

void read_outline(const Deck& deck, Document& document) {
    Outline outline(deck, document);
    outline.read();
}

} // namespace spice::editor
