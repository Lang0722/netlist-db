// The calls between the cells of a deck.
#include "language/calls.h"

#include <algorithm>
#include <map>
#include <string_view>
#include <utility>

#include "deck/paths.h"
#include "language/lookup.h"
#include "text/chars.h"

namespace spice::language {

namespace {

using std::string_view;

// A cell: the top level of `file`, or the subckt `def`
struct Cell {
    const SubcktDef* def = nullptr;
    std::uint32_t file = 0;

    bool operator==(const Cell& other) const { return def == other.def && file == other.file; }
};

Cell cell_of(Reader& reader, const SubcktDef& def) {
    return Cell{&def, reader.file_of(def.file)};
}

// The cell that holds the lines of `level` written in `file`
Cell cell_of(Reader& reader, std::uint32_t level, std::uint32_t file) {
    const SubcktDef* def = reader.document().levels[reader.cell_of(level)].subckt;
    return def != nullptr ? cell_of(reader, *def) : Cell{nullptr, file};
}

std::string name_of(Reader& reader, const Cell& cell) {
    const editor::Document& document = reader.document();
    if (cell.def != nullptr) return std::string(cell.def->name());
    const editor::File& file = document.files[cell.file];
    std::string name(file_name(file.path));
    if (!file.section.empty()) name += " (" + file.section + ")";
    return name;
}

CallItem item_of(Reader& reader, const Cell& cell) {
    const editor::Document& document = reader.document();
    CallItem item;
    item.name = name_of(reader, cell);
    if (cell.def == nullptr) {
        item.stands = Stands::TopLevel;
        item.detail = "top level";
        item.file = cell.file;
        item.range = span_at(0, document.files[cell.file].text.size());
        item.selection = span_at(0, 0);
        return item;
    }
    const Subckt& def = *cell.def->def;
    item.stands = Stands::Subckt;
    for (Span port : def.ports) {
        if (!item.detail.empty()) item.detail += ' ';
        item.detail += reader.text(cell.file, port);
    }
    item.file = cell.file;
    item.range = def.text;
    item.selection = def.name;
    return item;
}

// The entry of an X line: its text from its name to its subckt name
CallItem line_item(const LineAt& at, std::string detail) {
    const SubcktCall& call = at.line->subckt_call();
    CallItem item;
    item.stands = Stands::Line;
    item.name = std::string(at.line->name());
    item.detail = std::move(detail);
    item.file = at.file;
    Span name = at.line->name_span();
    item.range = span_at(name.start, call.subckt.end() - name.start);
    item.selection = name;
    return item;
}

// At most kMaxCalls of `calls`, then the count of the rest, at `from`
void limit(std::vector<Call>& calls, const CallItem& from) {
    if (calls.size() <= kMaxCalls) return;
    std::size_t more = calls.size() - kMaxCalls;
    calls.resize(kMaxCalls);
    Call rest;
    rest.item.name = "… " + std::to_string(more) + " more";
    rest.item.file = from.file;
    rest.item.range = from.selection;
    rest.item.selection = from.selection;
    calls.push_back(std::move(rest));
}

std::string count_text(std::size_t count) { return "×" + std::to_string(count); }

// The X lines that `cell` holds
std::vector<LineAt> lines_of(Reader& reader, const Cell& cell) {
    std::vector<LineAt> lines = lines_in(reader, [&](std::uint32_t level) {
        const SubcktDef* def = reader.document().levels[reader.cell_of(level)].subckt;
        return def == cell.def;
    });
    if (cell.def == nullptr) {
        auto elsewhere = [&](const LineAt& at) { return at.file != cell.file; };
        lines.erase(std::remove_if(lines.begin(), lines.end(), elsewhere), lines.end());
    }
    // (a section that several sections call is read once for each)
    auto same = [](const LineAt& a, const LineAt& b) {
        return a.file == b.file && a.line->name_span().start == b.line->name_span().start;
    };
    lines.erase(std::unique(lines.begin(), lines.end(), same), lines.end());
    return lines;
}

std::vector<Call> outgoing(Reader& reader, const Cell& cell, std::uint32_t holder,
                           Listing listing) {
    CallItem from = item_of(reader, cell);
    std::vector<Call> calls;
    // By the definition, else by the name in lower case: the call of each
    std::map<std::pair<const SubcktDef*, std::string>, std::size_t> groups;
    std::vector<std::size_t> counts;
    for (const LineAt& at : lines_of(reader, cell)) {
        Span callee = at.line->subckt_call().subckt;
        string_view name = at.line->text(callee);
        std::vector<const SubcktDef*> defs = callees(reader, at.level, *at.line);
        if (listing == Listing::ByLine) {
            std::string detail;
            for (const SubcktDef* def : defs) {
                if (!detail.empty()) detail += ", ";
                detail += name_of(reader, cell_of(reader, *def));
            }
            if (defs.empty()) detail = std::string(name) + ", no definition";
            Call call{line_item(at, detail), {}};
            if (at.file == holder) call.lines.push_back(at.line->name_span());
            calls.push_back(std::move(call));
            continue;
        }
        std::vector<std::pair<const SubcktDef*, std::string>> keys;
        for (const SubcktDef* def : defs) keys.emplace_back(def, "");
        if (defs.empty()) keys.emplace_back(nullptr, ascii_lower(name));
        for (const auto& key : keys) {
            auto known = groups.emplace(key, calls.size());
            if (known.second) {
                Call call;
                if (key.first != nullptr) {
                    call.item = item_of(reader, cell_of(reader, *key.first));
                } else {
                    call.item.name = std::string(name);
                    call.item.file = at.file;
                    call.item.range = callee;
                    call.item.selection = callee;
                }
                calls.push_back(std::move(call));
                counts.push_back(0);
            }
            std::size_t index = known.first->second;
            ++counts[index];
            if (at.file == holder && calls[index].lines.size() < kMaxLines) {
                calls[index].lines.push_back(callee);
            }
        }
    }
    if (listing == Listing::ByCell) {
        for (std::size_t k = 0; k < calls.size(); ++k) {
            bool defined = calls[k].item.stands == Stands::Subckt;
            calls[k].item.detail = count_text(counts[k]) + (defined ? "" : ", no definition");
        }
    }
    limit(calls, from);
    return calls;
}

std::vector<Call> incoming(Reader& reader, const Cell& cell, Listing listing) {
    std::vector<Call> calls;
    if (cell.def == nullptr) return calls; // nothing calls a top level
    CallItem to = item_of(reader, cell);
    std::vector<Cell> callers;
    std::vector<std::size_t> counts;
    for (const LineAt& at : lines_calling(reader, *cell.def)) {
        Cell caller = cell_of(reader, at.level, at.file);
        if (listing == Listing::ByLine) {
            Call call{line_item(at, "in " + name_of(reader, caller)), {at.line->name_span()}};
            calls.push_back(std::move(call));
            continue;
        }
        auto known = std::find(callers.begin(), callers.end(), caller);
        std::size_t index = static_cast<std::size_t>(known - callers.begin());
        if (known == callers.end()) {
            callers.push_back(caller);
            calls.push_back(Call{item_of(reader, caller), {}});
            counts.push_back(0);
        }
        ++counts[index];
        if (caller.file == at.file && calls[index].lines.size() < kMaxLines) {
            calls[index].lines.push_back(at.line->subckt_call().subckt);
        }
    }
    for (std::size_t k = 0; k < counts.size(); ++k) calls[k].item.detail = count_text(counts[k]);
    limit(calls, to);
    return calls;
}

// The cell whose calls the entry of the X line named at `place` has: the
// subckt it instantiates (`down`; none: no subckt has the name), else the
// cell that holds it. False when no X line is named there.
bool line_cell(Reader& reader, const Place& place, bool down, bool& has_cell, Cell& cell) {
    Asked asked;
    if (!asked_at(reader, place.file, place.offset, asked) || asked.line == nullptr) return false;
    const std::uint32_t level = asked.level;
    const ElementLine* line = asked.line;
    if (line->kind() != RecordKind::SubcktCall || line->name_span().start != place.offset) {
        return false;
    }
    if (!down) {
        has_cell = true;
        cell = cell_of(reader, level, place.file);
        return true;
    }
    std::vector<const SubcktDef*> defs = callees(reader, level, *line);
    has_cell = !defs.empty();
    if (has_cell) cell = cell_of(reader, *defs.front());
    return true;
}

} // namespace

const char* stands_name(Stands stands) {
    switch (stands) {
    case Stands::TopLevel: return "top";
    case Stands::Subckt: return "subckt";
    case Stands::Line: return "line";
    case Stands::Nothing: return "none";
    }
    return "";
}

Stands stands_of(std::string_view name) {
    if (name == "top") return Stands::TopLevel;
    if (name == "subckt") return Stands::Subckt;
    if (name == "line") return Stands::Line;
    return Stands::Nothing;
}

CallItemAnswer call_item(const std::vector<Place>& places, bool wait) {
    CallItemAnswer answer;
    for (const Place& place : places) {
        Reader& reader = place.deck->reader();
        std::uint32_t level = reader.level_at(place.file, place.offset);
        Asked asked;
        bool asks = asked_at(reader, place.file, place.offset, asked);
        if (asks && waits_for_facts(place, asked.level, wait)) {
            answer.waits = Waits{true, place.deck, ""};
            return answer;
        }
        Cell cell;
        bool found = false;
        bool names_subckt = asked.kind == Asked::Kind::Callee ||
                            asked.kind == Asked::Kind::Subckt ||
                            asked.kind == Asked::Kind::Model || asked.kind == Asked::Kind::Any ||
                            asked.kind == Asked::Kind::Definition;
        if (asks && names_subckt) {
            for (const Target& target : definitions(reader, asked)) {
                if (target.kind != Target::Kind::Subckt) continue;
                std::uint32_t def = reader.def_at(target.file, target.name.start);
                cell = cell_of(reader, *reader.document().defs[def].subckt);
                found = true;
                break;
            }
        }
        if (!found && level != editor::kNone) {
            cell = cell_of(reader, level, place.file);
            found = true;
        }
        if (!found) continue;
        answer.found = true;
        answer.deck = place.deck;
        answer.item = item_of(reader, cell);
        return answer;
    }
    return answer;
}

Calls calls(const Place& place, Stands stands, bool outgoing_calls, Listing listing, bool wait) {
    Calls answer;
    if (waits_for_deck(place, wait)) {
        answer.waits = Waits{true, place.deck, ""};
        return answer;
    }
    Reader& reader = place.deck->reader();
    Cell cell;
    bool has_cell = true;
    switch (stands) {
    case Stands::TopLevel: cell = Cell{nullptr, place.file}; break;
    case Stands::Subckt: {
        std::uint32_t def = reader.def_at(place.file, place.offset);
        const SubcktDef* subckt =
            def == editor::kNone ? nullptr : reader.document().defs[def].subckt;
        if (subckt == nullptr) return answer;
        cell = cell_of(reader, *subckt);
        break;
    }
    case Stands::Line:
        if (!line_cell(reader, place, outgoing_calls, has_cell, cell)) return answer;
        break;
    case Stands::Nothing: has_cell = false; break;
    }
    answer.known = true;
    if (!has_cell) return answer; // a name with no definition calls nothing
    answer.calls = outgoing_calls ? outgoing(reader, cell, place.file, listing)
                                  : incoming(reader, cell, listing);
    return answer;
}

} // namespace spice::language
