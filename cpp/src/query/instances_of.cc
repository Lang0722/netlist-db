#include <algorithm>

#include "query/other_runs.h"
#include "query/rejects.h"
#include "query/show.h"
#include "query/subckts.h"

namespace spice::query {

namespace {

using std::string;

// An X line that binds to the definition asked for, and the copies of
// its own definition where it does
struct CallingLine {
    DefId def;
    std::uint32_t elem = 0;
    Copies copies;
};

// The X lines that bind to `callee` in the binding nodes of their
// definitions, in the order of the deck
std::vector<CallingLine> calling_lines(const Hier& hier, DefId callee) {
    std::vector<CallingLine> lines;
    for (std::uint32_t n = 0; n < hier.nodes.size(); ++n) {
        if (!hier.binding_node(n)) continue;
        const HierNode& node = hier.nodes[n];
        for (std::uint32_t e = node.edges.start; e < node.edges.end; ++e) {
            const HierEdge& edge = hier.edges[e];
            if (edge.target != kNoNode && hier.nodes[edge.target].def == callee) {
                lines.push_back({node.def, edge.elem, node.copies});
            }
        }
    }
    std::sort(lines.begin(), lines.end(), [](const CallingLine& a, const CallingLine& b) {
        return a.def != b.def ? a.def < b.def : a.elem < b.elem;
    });
    // one entry for a line, with the copies of all its nodes
    std::size_t kept = 0;
    for (const CallingLine& line : lines) {
        if (kept > 0 && lines[kept - 1].def == line.def && lines[kept - 1].elem == line.elem) {
            lines[kept - 1].copies = sum(lines[kept - 1].copies, line.copies);
        } else {
            lines[kept++] = line;
        }
    }
    lines.resize(kept);
    return lines;
}

// The caveat of a definition that has a second definition: the lines and
// the copies come from the first one.
string dup_caveat(const Database& db, DefId def) {
    return "HSPICE rejects this deck: subckt `" + def_name(db, def) +
           "` is defined more than once (golden `dup_subckt`). The `X` lines and copies come "
           "from its first definition";
}

// The item of the answer for `line`, an X line that calls `callee`
InstanceRef instance_ref(const Database& db, DefId callee, const CallingLine& line) {
    const Def& d = db.def(line.def);
    const Element& x = d.elements[line.elem];
    Sym m = kNoSym;
    db.names.find("m", m);

    InstanceRef ref;
    ref.parent = def_name(db, line.def);
    ref.instance = string(db.name(x.name));
    ref.loc = loc_of(db, x.loc);
    for (const ParamDef& p : d.params_of(x)) {
        if (p.name == m) {
            ref.has_m = true;
            ref.m = param_shown(db, p);
        } else {
            ref.overrides.push_back(name_text(db, p));
        }
    }
    ref.has_copies = line.copies.has_count();
    ref.copies = line.copies.count;

    if (db.def(callee).has_dup) ref.caveats.push_back(dup_caveat(db, callee));
    if (line.def != callee && d.has_dup) ref.caveats.push_back(dup_caveat(db, line.def));
    string m_text;
    if (m != kNoSym && m_not_positive(db, x, d.params_of(x), m, m_text)) {
        ref.caveats.push_back("`m=" + m_text +
                              "`: HSPICE rejects an `X` line whose multiplier is zero or less on "
                              "an instance path (diagnostic `m_not_positive`). The copies still "
                              "count its instances");
    }
    if (db.hier.dup_element(line.def, x.name)) {
        ref.caveats.push_back("`" + ref.instance + "` names more than one line of `" +
                              ref.parent +
                              "` (diagnostic `duplicate_element`): HSPICE rejects the deck when "
                              "an instance path reaches it");
    }
    for (string& caveat : def_alter_caveats(db, line.def)) ref.caveats.push_back(std::move(caveat));
    for (string& caveat : elem_alter_caveats(db, line.def, x.name)) {
        ref.caveats.push_back(std::move(caveat));
    }
    return ref;
}

} // namespace

bool instances_of(const Database& db, std::string_view name, const Page& page,
                  Paged<InstanceRef>& answer, QueryError& error) {
    DefId id;
    if (!subckt_by_name(db, name, id, error)) return false;
    if (db.hier.too_large) {
        return bad_argument(error, "the hierarchy was not analysed (diagnostic "
                                   "`hierarchy_too_large`), so the `X` lines of a definition "
                                   "are not known");
    }
    const std::vector<CallingLine> lines = calling_lines(db.hier, id);
    PageRange range;
    if (!page_range(lines.size(), page, range, error)) return false;
    answer = paged<InstanceRef>(range, page);
    for (std::size_t k = range.first; k < range.last; ++k) {
        answer.items.push_back(instance_ref(db, id, lines[k]));
    }
    return true;
}

} // namespace spice::query
