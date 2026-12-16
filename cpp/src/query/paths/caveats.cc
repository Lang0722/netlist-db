#include "query/paths/caveats.h"

#include "query/rejects.h"
#include "query/show.h"

namespace spice::query {

namespace {

using std::string;

// An X line on the path whose node count is not the port count of the
// definition that it binds to (golden `hier_port_more`, `hier_port_fewer`)
void port_counts(const Database& db, const Walk& walked, std::vector<string>& caveats) {
    Capped capped("`X` line");
    for (const Walk::Line& line : walked.lines()) {
        if (line.binding == kNoDef) continue;
        const Def& holder = db.def(line.at.holder);
        const Element& x = holder.elements[line.at.elem];
        const std::size_t nodes = holder.pins_of(x).size();
        const std::size_t ports = db.def(line.binding).ports.size();
        if (nodes == ports) continue;
        capped.add(ticked(db.name(x.name)) + " has " + std::to_string(nodes) +
                   " nodes, but subckt `" + def_name(db, line.binding) + "` has " +
                   std::to_string(ports) +
                   " ports: HSPICE rejects the deck (diagnostic `port_count_mismatch`)");
    }
    capped.add_to(caveats);
}

// A definition of an instance on the path (or of the one that the last X
// line makes) in or below a call cycle
void call_cycle(const Database& db, const Walk& walked, std::vector<string>& caveats) {
    for (DefId def : walked.instance_defs()) {
        if (db.hier.defs[def.index].copies.kind != Copies::Kind::Cycle) continue;
        caveats.push_back("subckt `" + def_name(db, def) +
                          "` is in or below a call cycle (diagnostic `subckt_cycle`): HSPICE "
                          "rejects this deck");
        return;
    }
}

// `m` <= 0 on the element or on an X line of the path
void multipliers(const Database& db, const Walk& walked, std::vector<string>& caveats) {
    Sym m;
    if (!db.names.find("m", m)) return;
    Capped capped("line");
    for (const Walk::Line& line : walked.lines()) {
        const Def& holder = db.def(line.at.holder);
        const Element& x = holder.elements[line.at.elem];
        string text;
        if (!m_not_positive(db, x, holder.params_of(x), m, text)) continue;
        capped.add(ticked(db.name(x.name)) + " has `m=" + text +
                   "`: HSPICE rejects a multiplier of zero or less on an instance path "
                   "(diagnostic `m_not_positive`)");
    }
    capped.add_to(caveats);
}

// A name of more than one line of its definition: the walk took the first
// line.
void duplicate_names(const Database& db, const Walk& walked, std::vector<string>& caveats) {
    Capped capped("name");
    for (const Walk::Line& line : walked.lines()) {
        const Def& holder = db.def(line.at.holder);
        const Element& x = holder.elements[line.at.elem];
        if (!db.hier.dup_element(line.at.holder, x.name)) continue;
        const char* why = holder.has_if ? "the lines can be in different `.if` branches"
                                        : "HSPICE rejects this deck";
        capped.add(ticked(db.name(x.name)) + " names more than one element line in `" +
                   def_name(db, line.at.holder) + "`: " + why +
                   " (diagnostic `duplicate_element`). This answer uses the first line");
    }
    capped.add_to(caveats);
}

// A definition on the path that is defined more than once
void duplicate_subckts(const Database& db, const Walk& walked, std::vector<string>& caveats) {
    Capped capped("subckt");
    for (DefId def : walked.instance_defs()) {
        if (!db.def(def).has_dup) continue;
        capped.add("HSPICE rejects this deck: subckt `" + def_name(db, def) +
                   "` is defined more than once (golden `dup_subckt`). Queries use the first "
                   "definition");
    }
    capped.add_to(caveats);
}

} // namespace

void Capped::add(string text) {
    if (first_.empty()) {
        first_ = std::move(text);
    } else {
        ++more_;
    }
}

void Capped::add_to(std::vector<string>& caveats) const {
    if (first_.empty()) return;
    string text = first_;
    if (more_ == 1) {
        text += " (1 more " + string(what_) + " on the path has the same problem)";
    } else if (more_ > 1) {
        text += " (" + std::to_string(more_) + " more " + what_ +
                "s on the path have the same problem)";
    }
    caveats.push_back(std::move(text));
}

std::vector<string> path_caveats(const Database& db, const Walk& walked) {
    std::vector<string> caveats;
    port_counts(db, walked, caveats);
    call_cycle(db, walked, caveats);
    multipliers(db, walked, caveats);
    duplicate_names(db, walked, caveats);
    duplicate_subckts(db, walked, caveats);
    return caveats;
}

} // namespace spice::query
