// The answer `instances_of`, from the bindings of the hierarchy facts.
#include "query/instances_of.h"

#include <set>

#include "hier/instance.h"
#include "hier/roots.h"
#include "query/duplicates.h"
#include "query/multiplier.h"
#include "query/other_runs.h"
#include "query/show.h"
#include "query/subckts.h"
#include "query/suggest.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// `def`: null for a line with no definition to bind to
InstanceRef instance_ref(const Session& session, const HierFacts::XLine& x, const SubcktDef* def,
                         bool duplicate) {
    const SubcktDef* parent = x.owner;
    const ElementLine& line = *x.line;
    InstanceRef ref;
    ref.parent = def_name(parent);
    ref.instance = string(line.name());
    ref.loc = session.loc(line.file, line.name_span().line);
    for (const KeyValue& item : line.subckt_call().params) {
        const string_view key = line.text(item.key);
        const string text =
            item.value.is_set() ? one_line(line.text(item.value.text()), item.value.quoted()) : "";
        if (is_multiplier(key)) {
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
        if (binding.def == def) ref.copies = binding.count;
    }
    if (def == nullptr) {
        ref.caveats.push_back(ticked(line.text(line.subckt_call().subckt)) +
                              " has no visible definition (diagnostic `unresolved_subckt`): the "
                              "line makes no instance");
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
    if (def != nullptr && !def->replaced.empty()) ref.caveats.push_back(duplicate_subckt(*def));
    if (parent != nullptr && parent != def && !parent->replaced.empty()) {
        ref.caveats.push_back(duplicate_subckt(*parent));
    }
    if (parent == nullptr) {
        append(ref.caveats, line_alter_caveats(session, line.name()));
    }
    return ref;
}

} // namespace

bool instances_of(const Session& session, string_view name, const Page& page,
                  Paged<InstanceRef>& answer, QueryError& error) {
    const FoundDefinition found = find_definition(session.netlist(), name);
    const SubcktDef* def = found.def;
    // A name that no definition has can be one that X lines call
    const bool only_called = found.result == FoundDefinition::Result::NotFound &&
                             !session.unbound_lines(name).empty();
    if (!only_called && !subckt_found(found, name, error)) return false;
    const std::vector<const HierFacts::XLine*>& lines =
        only_called ? session.unbound_lines(name) : session.bound_lines(*def);
    PageRange range;
    if (!page_range(lines.size(), page, range, error)) return false;
    answer = paged<InstanceRef>(range, page);
    // The lines of a name that more than one line of their level has, of
    // the levels of the page
    std::set<const ElementLine*> duplicates;
    std::set<const SubcktDef*> checked;
    for (std::size_t k = range.first; k < range.last; ++k) {
        const SubcktDef* parent = lines[k]->owner;
        if (!checked.insert(parent).second) continue;
        const Level& level = parent == nullptr ? session.netlist().top : parent->body;
        const std::vector<DuplicateName>& dups =
            session.with_readers([&](Readers& readers) -> const std::vector<DuplicateName>& {
                return readers.duplicates_of(level);
            });
        for (const DuplicateName& dup : dups) {
            duplicates.insert(dup.line);
            duplicates.insert(dup.first);
        }
    }
    for (std::size_t k = range.first; k < range.last; ++k) {
        const HierFacts::XLine& x = *lines[k];
        answer.items.push_back(instance_ref(session, x, def, duplicates.count(x.line) != 0));
    }
    return true;
}

} // namespace spice::query
