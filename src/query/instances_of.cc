// The answer `instances_of`, from the bindings of the hierarchy facts.
#include "query/instances_of.h"

#include <set>

#include "hier/roots.h"
#include "query/duplicates.h"
#include "query/multiplier.h"
#include "query/show.h"
#include "query/subckts.h"
#include "query/suggest.h"
#include "query/written.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

string dup_caveat(const SubcktDef& def) {
    return "HSPICE rejects this deck: subckt " + ticked(qualified_name(def)) +
           " is defined more than once (golden `dup_subckt`). The `X` lines and copies come from "
           "its last definition";
}

// The `.alter` runs that change the line `name` of the top level
std::vector<string> alter_caveats(const Session& session, string_view name) {
    std::vector<string> caveats;
    const std::vector<Level>& alters = session.netlist().alters;
    for (std::size_t k = 0; k < alters.size(); ++k) {
        for (const ElementLine& line : alters[k].elements) {
            if (!equals_ignore_case(line.name(), name)) continue;
            const Loc loc = session.loc(line.file, line.name_span().line);
            caveats.push_back(ticked(name) + " is changed by .alter #" + std::to_string(k + 1) +
                              " at " + loc.file + ":" + std::to_string(loc.line) +
                              ": this answer describes the first run (golden `alter`: the "
                              "changes of the `.alter` blocks accumulate over the runs)");
        }
    }
    return caveats;
}

InstanceRef instance_ref(const Session& session, const SubcktDef* parent, const ElementLine& line,
                         const SubcktDef& def, const HierFacts::XLine& x, bool duplicate) {
    InstanceRef ref;
    ref.parent = def_name(parent);
    ref.instance = string(line.name());
    ref.loc = session.loc(line.file, line.name_span().line);
    for (const KeyValue& item : line.subckt_call().params) {
        const string_view key = line.text(item.key);
        const string text =
            item.value.is_set() ? one_line(line.text(item.value.text()), item.value.quoted()) : "";
        if (equals_ignore_case(key, "m")) {
            ref.has_m = true;
            ref.m = text;
        } else {
            ref.overrides.push_back({string(key), text});
        }
    }
    // The copies of the parent where the line binds to `def`: a number when
    // the copies of the parent are known
    ref.has_copies = session.root_kind() != RootKind::None &&
                     (parent == nullptr || copies_of(session, *parent).has_count);
    for (const HierFacts::Binding& binding : x.bindings) {
        if (binding.def == &def) ref.copies = add_counts(ref.copies, binding.count);
    }
    if (duplicate) {
        ref.caveats.push_back(ticked(line.name()) + " names more than one line of " +
                              ticked(def_name(parent)) +
                              " (diagnostic `duplicate_element`): HSPICE rejects the deck when an "
                              "instance path reaches it");
    }
    string m;
    if (m_not_positive(line, m)) {
        ref.caveats.push_back("`m=" + m +
                              "`: HSPICE rejects an `X` line whose multiplier is zero or less on "
                              "an instance path (diagnostic `m_not_positive`). The copies still "
                              "count its instances");
    }
    if (!def.replaced.empty()) ref.caveats.push_back(dup_caveat(def));
    if (parent != nullptr && parent != &def && !parent->replaced.empty()) {
        ref.caveats.push_back(dup_caveat(*parent));
    }
    if (parent == nullptr) {
        for (string& caveat : alter_caveats(session, line.name())) {
            ref.caveats.push_back(std::move(caveat));
        }
    }
    return ref;
}

} // namespace

bool instances_of(const Session& session, string_view name, const Page& page,
                  Paged<InstanceRef>& answer, QueryError& error) {
    FoundDefinition found = find_definition(session.netlist(), name);
    if (!subckt_found(found, name, error)) return false;
    const SubcktDef& def = *found.def;
    const HierFacts& facts = session.facts();

    // (the definition that holds the line, the line)
    std::vector<std::pair<const SubcktDef*, const ElementLine*>> lines;
    auto add_lines = [&](const SubcktDef* parent, const Level& level) {
        for (const ElementLine* line : written_elements(level)) {
            const HierFacts::XLine* x = facts.x_line(line);
            if (x == nullptr) continue;
            for (const HierFacts::Binding& binding : x->bindings) {
                if (binding.def != &def) continue;
                lines.emplace_back(parent, line);
                break;
            }
        }
    };
    add_lines(nullptr, session.netlist().top);
    for (const SubcktDef* parent : all_definitions(session.netlist())) {
        add_lines(parent, parent->body);
    }
    PageRange range;
    if (!page_range(lines.size(), page, range, error)) return false;
    answer = paged<InstanceRef>(range, page);
    // The lines of a name that more than one line of their level has, of
    // the levels of the page
    std::set<const ElementLine*> duplicates;
    std::set<const SubcktDef*> checked;
    for (std::size_t k = range.first; k < range.last; ++k) {
        const SubcktDef* parent = lines[k].first;
        if (!checked.insert(parent).second) continue;
        const Level& level = parent == nullptr ? session.netlist().top : parent->body;
        for (const DuplicateName& dup : duplicate_names(level)) {
            duplicates.insert(dup.line);
            duplicates.insert(dup.first);
        }
    }
    for (std::size_t k = range.first; k < range.last; ++k) {
        const auto& [parent, line] = lines[k];
        answer.items.push_back(instance_ref(session, parent, *line, def, *facts.x_line(line),
                                            duplicates.count(line) != 0));
    }
    return true;
}

} // namespace spice::query
