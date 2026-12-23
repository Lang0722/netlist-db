// How the answers show what they name.
#include "query/show.h"

#include <algorithm>
#include <utility>

#include "hier/roots.h"
#include "query/session.h"
#include "text/chars.h"

namespace spice::query {

namespace {

constexpr std::size_t kLineMax = 120;

bool is_continuation(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

} // namespace

std::string def_name(const SubcktDef* def) {
    return def == nullptr ? "(top level)" : qualified_name(*def);
}

std::string duplicate_subckt(const SubcktDef& def) {
    return "HSPICE rejects this deck: subckt " + ticked(qualified_name(def)) +
           " is defined more than once (golden `dup_subckt`). Queries use the last definition";
}

std::string loc_text(const Session& session, const SourceFile* file, std::uint32_t line) {
    const Loc loc = session.loc(file, line);
    return loc.file + ":" + std::to_string(loc.line);
}

std::string def_place(const SubcktDef* def) {
    return def == nullptr ? "at the top level" : "in subckt " + ticked(qualified_name(*def));
}

std::string kind_name(RecordKind kind, char letter) {
    switch (kind) {
    case RecordKind::Resistor: return "resistor";
    case RecordKind::Capacitor: return "capacitor";
    case RecordKind::Inductor: return "inductor";
    case RecordKind::VoltageSource: return "vsource";
    case RecordKind::CurrentSource: return "isource";
    case RecordKind::Mosfet: return "mosfet";
    case RecordKind::Bjt: return "bjt";
    case RecordKind::Diode: return "diode";
    case RecordKind::SubcktCall: return "instance";
    default: break;
    }
    letter = ascii_lower(letter);
    if (letter < 'a' || letter > 'z') return "other";
    return std::string(1, letter);
}

std::string kind_name(RecordKind kind, std::string_view name) {
    return kind_name(kind, name.empty() ? '\0' : name.front());
}

std::string ticked(std::string_view text) { return "`" + std::string(text) + "`"; }

const char* plural(std::size_t count, const char* one, const char* many) {
    return count == 1 ? one : many;
}

std::string counted(std::size_t count, const char* one, const char* many) {
    return std::to_string(count) + " " + plural(count, one, many);
}

std::string line_at(std::string_view text, std::size_t at) {
    if (at > text.size()) at = text.size();
    std::size_t start = at == 0 ? std::string_view::npos : text.rfind('\n', at - 1);
    start = start == std::string_view::npos ? 0 : start + 1;
    std::size_t end = text.find('\n', at);
    if (end == std::string_view::npos) end = text.size();
    std::string_view line = trim(text.substr(start, end - start));
    std::size_t cut = 0;
    std::size_t characters = 0;
    while (cut < line.size() && characters < kLineMax) {
        ++cut;
        while (cut < line.size() && is_continuation(line[cut])) ++cut;
        ++characters;
    }
    if (cut == line.size()) return std::string(line);
    return std::string(line.substr(0, cut)) + "...";
}

void append(std::vector<std::string>& caveats, std::vector<std::string> more) {
    for (std::string& caveat : more) caveats.push_back(std::move(caveat));
}

void append_new(std::vector<std::string>& caveats, const std::vector<std::string>& more) {
    for (const std::string& caveat : more) {
        if (std::find(caveats.begin(), caveats.end(), caveat) == caveats.end()) {
            caveats.push_back(caveat);
        }
    }
}

std::string capped_list(const std::vector<std::string>& items, std::size_t max) {
    std::string text;
    for (std::size_t k = 0; k < items.size() && k < max; ++k) {
        if (k > 0) text += ", ";
        text += items[k];
    }
    if (items.size() > max) text += ", and " + std::to_string(items.size() - max) + " more";
    return text;
}

void Capped::add(std::string text) {
    if (first_.empty()) {
        first_ = std::move(text);
    } else {
        ++more_;
    }
}

void Capped::add_to(std::vector<std::string>& caveats) const {
    if (first_.empty()) return;
    std::string text = first_;
    if (more_ == 1) {
        text += " (1 more " + std::string(what_) + " on the path has the same problem)";
    } else if (more_ > 1) {
        text += " (" + std::to_string(more_) + " more " + what_ +
                "s on the path have the same problem)";
    }
    caveats.push_back(std::move(text));
}

} // namespace spice::query
