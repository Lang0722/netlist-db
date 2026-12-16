#include "query/hier/analyze.h"

#include <algorithm>

#include "query/hier/checks.h"

namespace spice::query {

namespace {

using std::uint32_t;
using std::uint64_t;

// Adds `a` to `total`. False when the sum is more than 2^64.
bool add_to(uint64_t& total, uint64_t a) {
    total += a;
    return total >= a;
}

// Adds `a * b` to `total`. False when the product or the sum is more than
// 2^64.
bool add_product(uint64_t& total, uint64_t a, uint64_t b) {
    if (a != 0 && b > UINT64_MAX / a) return false;
    return add_to(total, a * b);
}

// ------------------------------------------------------------- the copies

// Sets the copies of each node of `s`: 1 for the root node, and for each
// other node the sum of the copies of the nodes that call it, once for
// each X line. Returns whether a call cycle that a path from the root
// reaches makes a node infinite.
bool propagate_copies(const Database& db, Searched& s) {
    const std::size_t n_nodes = s.nodes.size();
    std::vector<uint64_t> count(n_nodes);
    std::vector<bool> overflow(n_nodes);
    std::vector<bool> infinite(n_nodes);
    if (s.root_node != kNoNode) count[s.root_node] = 1;
    // In an order where each node comes after the nodes that call it (but
    // for the edges that close a cycle). An analysis that stopped has no
    // such order.
    if (s.too_large) s.post.clear();
    for (auto node = s.post.rbegin(); node != s.post.rend(); ++node) {
        const uint32_t n = *node;
        const uint64_t copies = count[n];
        const bool over = overflow[n];
        // (a cycle that no path from the root reaches makes nothing)
        if (s.state[n].cyclic && (over || copies != 0)) infinite[n] = true;
        const bool endless = infinite[n];
        for (uint32_t e = s.nodes[n].edges.start; e < s.nodes[n].edges.end; ++e) {
            const uint32_t t = s.edges[e].target;
            if (t == kNoNode) continue;
            if (over || !add_to(count[t], copies)) overflow[t] = true;
            if (endless) infinite[t] = true;
        }
    }
    for (std::size_t n = 0; n < n_nodes; ++n) {
        Copies& copies = s.nodes[n].copies;
        if (s.too_large) {
            copies = Copies::none(Copies::Kind::TooLarge);
        } else if (db.root.kind == Root::Kind::None) {
            copies = Copies::none(Copies::Kind::NoRoot);
        } else if (infinite[n]) {
            copies = Copies::none(Copies::Kind::Cycle);
        } else if (overflow[n]) {
            copies = Copies::none(Copies::Kind::Overflow);
        } else {
            copies = Copies::of(count[n]);
        }
    }
    return std::find(infinite.begin(), infinite.end(), true) != infinite.end();
}

// What the analysis found about each definition, but for its `x_lines`.
// The copies of a definition are those of its nodes together.
std::vector<DefHier> def_facts(const Searched& s) {
    std::vector<DefHier> defs(s.first_node.size());
    for (std::size_t i = 0; i < defs.size(); ++i) {
        DefHier& d = defs[i];
        d.first_node = s.first_node[i];
        d.devices = s.defs.devices[i];
        d.scoped = s.scoped[i];
        d.hot = s.hot[i];
        if (d.first_node == kNoNode) {
            // not analysed: it is not used, or the analysis stopped
            d.copies = Copies::none(s.defs.active[i] ? Copies::Kind::TooLarge
                                                     : Copies::Kind::Inactive);
            continue;
        }
        d.copies = s.nodes[d.first_node].copies;
        for (uint32_t n = s.nodes[d.first_node].next; n != kNoNode; n = s.nodes[n].next) {
            d.copies = sum(d.copies, s.nodes[n].copies);
        }
    }
    return defs;
}

// Sets the `x_lines` of each definition: each X line counts once for
// each definition that it binds to in the binding nodes of its own
// definition.
void count_x_lines(Hier& hier) {
    std::vector<DefId> targets; // of one X line
    for (uint32_t i = 0; i < hier.defs.size(); ++i) {
        const uint32_t first = hier.first_node(DefId{i});
        if (first == kNoNode) continue;
        for (uint32_t j = 0; j < hier.nodes[first].edges.size(); ++j) {
            targets.clear();
            for (uint32_t n = first; n != kNoNode; n = hier.next_binding_node(n)) {
                const uint32_t target = hier.edges[hier.nodes[n].edges.start + j].target;
                if (target != kNoNode) targets.push_back(hier.nodes[target].def);
            }
            std::sort(targets.begin(), targets.end());
            targets.erase(std::unique(targets.begin(), targets.end()), targets.end());
            for (DefId target : targets) ++hier.defs[target.index].x_lines;
        }
    }
}

// ------------------------------------------------------ the expanded totals

// The types of devices that the totals count apart: the types with a
// reader, then one for each letter with none, then the names that start
// with no letter.
constexpr std::size_t kDeviceTypes = 35;

std::size_t device_type(const Element& e) {
    if (e.kind != ElemKind::Other) return static_cast<std::size_t>(e.kind);
    return e.letter >= 'a' && e.letter <= 'z' ? 8 + static_cast<std::size_t>(e.letter - 'a') : 34;
}

// Sets the totals of the expanded hierarchy of `db`, where every copy is
// a count: the devices by type, the instances, and the parasitic R and C
// of the included DSPF files. False when a total is more than 2^64.
bool expanded_totals(const Database& db, Hier& hier) {
    uint64_t totals[kDeviceTypes] = {};
    std::string_view names[kDeviceTypes];
    uint64_t instances = 0;
    uint64_t capacitors = 0;
    uint64_t resistors = 0;
    for (std::size_t i = 0; i < db.defs.size(); ++i) {
        const uint64_t copies = hier.defs[i].copies.count;
        if (copies == 0) continue;
        if (i != kRoot.index && !add_to(instances, copies)) return false;
        if (i < db.parasitic_counts.size()) {
            const dspf::RcCounts& counts = db.parasitic_counts[i];
            if (!add_product(capacitors, counts.capacitors, copies) ||
                !add_product(resistors, counts.resistors, copies)) {
                return false;
            }
        }
        if (hier.defs[i].devices == 0) continue;
        for (const Element& e : db.defs[i].elements) {
            if (e.alter != 0 || e.kind == ElemKind::Instance) continue;
            const std::size_t type = device_type(e);
            if (!add_to(totals[type], copies)) return false;
            names[type] = kind_name(e.kind, e.letter);
        }
    }
    // (the root definition is not an instance)
    if (db.root.kind == Root::Kind::Subckt) --instances;
    hier.has_expanded = true;
    hier.expanded_instances = instances;
    for (std::size_t type = 0; type < kDeviceTypes; ++type) {
        if (totals[type] == 0) continue;
        hier.expanded_devices.push_back({std::string(names[type]), totals[type]});
    }
    std::sort(hier.expanded_devices.begin(), hier.expanded_devices.end(),
              [](const TypeTotal& a, const TypeTotal& b) { return a.type < b.type; });
    if (capacitors > 0) hier.expanded_parasitics.push_back({"capacitor", capacitors});
    if (resistors > 0) hier.expanded_parasitics.push_back({"resistor", resistors});
    return true;
}

// Whether a definition of `hier` has copies of the kind `kind`
bool has_copies_of(const Hier& hier, Copies::Kind kind) {
    return std::any_of(hier.defs.begin(), hier.defs.end(),
                       [kind](const DefHier& d) { return d.copies.kind == kind; });
}

// Sets the expanded totals of `hier`, with their note: why there are
// none, or the caveats of `rejections`.
void set_expanded(const Database& db, Hier& hier, const Rejections& rejections) {
    if (hier.too_large) {
        hier.expanded_note = "too many lookup contexts (diagnostic `hierarchy_too_large`)";
    } else if (db.root.kind == Root::Kind::None) {
        hier.expanded_note = "no top-level instances";
    } else if (has_copies_of(hier, Copies::Kind::Cycle)) {
        hier.expanded_note = "a call cycle: a definition is instantiated inside an instance of "
                             "itself, and HSPICE rejects the deck (diagnostic `subckt_cycle`)";
    } else if (has_copies_of(hier, Copies::Kind::Overflow)) {
        hier.expanded_note = "overflow: more than 2^64 instances";
    } else if (!expanded_totals(db, hier)) {
        hier.expanded_note = "overflow: more than 2^64 devices";
    } else {
        hier.expanded_note = rejections.note();
    }
}

} // namespace

void analyze(const Database& db, const LoadFacts& facts, Hier& hier, std::vector<Diag>& diags,
             std::size_t budget) {
    Searched s(db);
    search(db, budget, s);
    const bool infinite = propagate_copies(db, s);
    hier.too_large = s.too_large;
    hier.reached_nodes = s.reached_nodes;
    hier.bind_steps = s.bind_steps;
    hier.defs = def_facts(s);
    hier.nodes = std::move(s.nodes);
    hier.edges = std::move(s.edges);
    // (an analysis that stopped left nodes without edges)
    if (!s.too_large) count_x_lines(hier);

    const Rejections rejections = check_hierarchy(db, hier, s, facts, infinite, diags);
    if (s.too_large) {
        diags.push_back(diag(
            Level::Warning, "hierarchy_too_large",
            "the nested definitions are used in too many combinations along the instance paths "
            "(the analysis needs more than " +
                std::to_string(s.budget) +
                " context entries, nodes, edges, lookups in long contexts and cycle-check "
                "entries): the hierarchy was not analysed, so copies, expanded totals, `x_lines` "
                "and `X` line bindings are not given (`null`)"));
    }
    set_expanded(db, hier, rejections);
}

} // namespace spice::query
