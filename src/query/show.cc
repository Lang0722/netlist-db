// How the answers show what they name.
#include "query/show.h"

#include <algorithm>
#include <utility>

#include "hier/roots.h"
#include "query/session.h"
#include "text/chars.h"

namespace spice::query {

std::string def_name(const SubcktDef* def) {
    return def == nullptr ? "(top level)" : qualified_name(*def);
}

std::string duplicate_subckt(const SubcktDef& def) {
    return "HSPICE rejects this deck: subckt " + ticked(qualified_name(def)) +
           " is defined more than once. Queries use the last definition";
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
    case RecordKind::Port: return "port";
    case RecordKind::Mosfet: return "mosfet";
    case RecordKind::Bjt: return "bjt";
    case RecordKind::Jfet: return "jfet";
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

const char* kind_name(dspf::RcLetter letter) {
    return letter == dspf::RcLetter::R ? "resistor" : "capacitor";
}

const char* plural(std::size_t count, const char* one, const char* many) {
    return count == 1 ? one : many;
}

std::string counted(std::size_t count, const char* one, const char* many) {
    return std::to_string(count) + " " + plural(count, one, many);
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
