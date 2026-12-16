#include "query/hier/checks.h"

#include <algorithm>
#include <unordered_map>

#include "query/hier/messages.h"
#include "query/rejects.h"

namespace spice::query {

namespace {

using std::uint32_t;

// Whether an instance path from the root reaches `def`. An analysis that
// stopped does not know the paths: it says yes.
bool on_path(const Hier& hier, DefId def) { return hier.too_large || hier.reached(def); }

// ------------------------------------------------------------ call cycles

// The diagnostics of the call cycles that the search reported, and the
// note that there can be more
void cycle_diags(const Database& db, const Searched& s, bool infinite, std::vector<Diag>& diags) {
    // A cycle is on an instance path from the root when its first node is
    bool some_reached = false;
    for (const CycleReport& cycle : s.cycles.cycles) {
        const bool reached = cycle.first < s.reached_nodes;
        some_reached = some_reached || reached;
        diags.push_back(cycle_diag(db, cycle.steps, reached));
    }
    if (!s.cycles.more) return;
    std::string message;
    if (s.cycles.cycles.size() >= kMaxCycles) {
        message = "only the first " + std::to_string(kMaxCycles) +
                  " call cycles are reported: the deck can have more";
    } else {
        message = "the search for call cycles stopped after " + std::to_string(kMaxCycleSteps) +
                  " steps: the deck can have more call cycles than the " +
                  std::to_string(s.cycles.cycles.size()) + " reported";
    }
    diags.push_back(diag(infinite || some_reached ? Level::Error : Level::Warning, "subckt_cycle",
                         std::move(message)));
}

// --------------------------------------- X lines with no visible definition

// The types of the `.model` cards of the first run, by scope and name:
// an X line can call a model of a Verilog-A module.
class ModelTypes {
  public:
    explicit ModelTypes(const Database& db) : db_(db) {
        for (uint32_t i = 0; i < db.defs.size(); ++i) {
            for (const ModelDef& model : db.defs[i].models) {
                // (of two cards with one name, the first)
                if (model.alter == 0) types_.emplace(def_key(DefId{i}, model.name), model.kind);
            }
        }
    }

    // Sets `type` to the type of the card named `name` that is visible
    // from `def`: in it, in a definition that it is written inside, or
    // at the top level. False when there is none.
    bool visible(DefId def, Sym name, Sym& type) const {
        for (DefId at = def;; at = db_.def(at).parent == kNoDef ? kRoot : db_.def(at).parent) {
            auto found = types_.find(def_key(at, name));
            if (found != types_.end()) {
                type = found->second;
                return true;
            }
            if (at == kRoot) return false;
        }
    }

  private:
    const Database& db_;
    std::unordered_map<std::uint64_t, Sym> types_;
};

// The diagnostics of the X lines of `s.unbound`, one for each line: on
// its instance paths only, for a definition that the root reaches.
// Counts the lines of each kind in `counts`.
void unresolved_diags(const Database& db, const Hier& hier, const Searched& s,
                      Rejections& counts, std::vector<Diag>& diags) {
    // By line: the nodes of its definition where it has no definition
    std::vector<Unbound> unbound;
    for (const Unbound& u : s.unbound) {
        if (hier.binding_node(u.node)) unbound.push_back(u);
    }
    if (unbound.empty()) return;
    auto def_of = [&](const Unbound& u) { return hier.nodes[u.node].def; };
    std::sort(unbound.begin(), unbound.end(), [&](const Unbound& a, const Unbound& b) {
        return def_of(a) != def_of(b) ? def_of(a) < def_of(b) : a.elem < b.elem;
    });

    const ModelTypes models(db);
    for (std::size_t first = 0, next = 0; first < unbound.size(); first = next) {
        UnresolvedLine line;
        line.def = def_of(unbound[first]);
        line.elem = unbound[first].elem;
        line.missing = Copies::of(0);
        for (next = first; next < unbound.size() && def_of(unbound[next]) == line.def &&
                           unbound[next].elem == line.elem;
             ++next) {
            line.missing = sum(line.missing, hier.nodes[unbound[next].node].copies);
        }
        line.total = hier.defs[line.def.index].copies;
        line.failing_contexts = next - first;
        line.contexts = hier.binding_nodes(line.def);

        // A visible model card decides: a type that HSPICE builds in is
        // never a Verilog-A module, also with a `.hdl` line.
        const Sym callee = db.def(line.def).elements[line.elem].callee;
        Sym model_type = kNoSym;
        OtherDefinition other = OtherDefinition::None;
        if (callee != kNoSym && models.visible(line.def, callee, model_type)) {
            if (!is_builtin_model_type(db.name(model_type))) other = OtherDefinition::Model;
        } else if (db.hdl) {
            other = OtherDefinition::Hdl;
        } else if (db.has_protected) {
            other = OtherDefinition::Protected;
        }
        if (line.missing.has_count() && line.missing.count > 0) {
            switch (other) {
            case OtherDefinition::None: ++counts.unresolved; break;
            case OtherDefinition::Protected: ++counts.unresolved_protected; break;
            default: ++counts.unresolved_verilog_a; break;
            }
        }
        if (hier.reached(line.def)) {
            diags.push_back(unresolved_on_path(db, line, other, model_type));
        } else {
            diags.push_back(unresolved_imagined(db, line, s.alone[line.def.index]));
        }
    }
}

// ------------------------------------------------------------ port counts

// An X line whose node count is not the port count of `callee`, the
// definition that it binds to
struct PortMismatch {
    DefId def;
    uint32_t elem = 0;
    DefId callee;
};

// The mismatches in the binding nodes of each definition
std::vector<PortMismatch> port_mismatches(const Database& db, const Hier& hier) {
    std::vector<PortMismatch> bad;
    for (uint32_t n = 0; n < hier.nodes.size(); ++n) {
        if (!hier.binding_node(n)) continue;
        const HierNode& node = hier.nodes[n];
        const Def& d = db.def(node.def);
        for (uint32_t e = node.edges.start; e < node.edges.end; ++e) {
            const HierEdge& edge = hier.edges[e];
            if (edge.target == kNoNode) continue;
            const DefId callee = hier.nodes[edge.target].def;
            if (d.elements[edge.elem].pins.size() != db.def(callee).ports.size()) {
                bad.push_back({node.def, edge.elem, callee});
            }
        }
    }
    return bad;
}

// `port_mismatches` for an analysis that stopped, which has no bindings:
// it checks the X lines that bind the same way in every context, to a
// definition nested in their own, or by a name that no scope nests.
std::vector<PortMismatch> port_mismatches_unbound(const Database& db, const Searched& s) {
    std::vector<PortMismatch> bad;
    for (uint32_t i = 0; i < db.defs.size(); ++i) {
        if (!s.defs.active[i]) continue;
        const DefId id{i};
        const Def& d = db.defs[i];
        for (uint32_t j : s.defs.x_lines.row(i)) {
            const Element& x = d.elements[j];
            if (x.callee == kNoSym) continue;
            DefId callee = id == kRoot ? kNoDef : db.def_named(id, x.callee);
            if (callee == kNoDef && !s.nested_in.has(x.callee)) {
                callee = db.def_named(kRoot, x.callee);
            }
            if (callee != kNoDef && x.pins.size() != db.def(callee).ports.size()) {
                bad.push_back({id, j, callee});
            }
        }
    }
    return bad;
}

// The diagnostics of the X lines whose node count is not the port count
// of the definition that they bind to: one for each X line, for the first
// such definition. Returns the number of them on instance paths.
std::size_t port_diags(const Database& db, const Hier& hier, const Searched& s,
                       std::vector<Diag>& diags) {
    std::vector<PortMismatch> bad =
        hier.too_large ? port_mismatches_unbound(db, s) : port_mismatches(db, hier);
    std::sort(bad.begin(), bad.end(), [](const PortMismatch& a, const PortMismatch& b) {
        if (a.def != b.def) return a.def < b.def;
        if (a.elem != b.elem) return a.elem < b.elem;
        return a.callee < b.callee;
    });
    std::size_t rejected = 0;
    for (std::size_t k = 0; k < bad.size(); ++k) {
        if (k > 0 && bad[k].def == bad[k - 1].def && bad[k].elem == bad[k - 1].elem) continue;
        const bool reached = on_path(hier, bad[k].def);
        if (reached) ++rejected;
        diags.push_back(port_diag(db, bad[k].def, bad[k].elem, bad[k].callee, reached));
    }
    return rejected;
}

// ---------------------------------------------------------------- `m` <= 0

// The diagnostics of the lines with `m` <= 0 of the active definitions.
// Returns the number of them on instance paths.
std::size_t m_diags(const Database& db, const Hier& hier, const std::vector<bool>& active,
                    std::vector<Diag>& diags) {
    Sym m;
    if (!db.names.find("m", m)) return 0;
    std::size_t rejected = 0;
    std::string text;
    for (uint32_t i = 0; i < db.defs.size(); ++i) {
        if (!active[i]) continue;
        const Def& d = db.defs[i];
        const bool reached = on_path(hier, DefId{i});
        for (const Element& e : d.elements) {
            if (e.alter != 0 || !m_not_positive(db, e, d.params_of(e), m, text)) continue;
            if (reached) ++rejected;
            diags.push_back(m_diag(db, DefId{i}, e, text, reached));
        }
    }
    return rejected;
}

// -------------------------------------------------- names given twice

// An element line of the first run of an active definition that has the
// name of an earlier line of its definition
struct RepeatedName {
    DefId def;
    uint32_t elem = 0;
};

// Those lines, in the order of the deck
std::vector<RepeatedName> repeated_names(const Database& db, const std::vector<bool>& active) {
    // By name: the last definition that has it
    std::vector<uint32_t> seen_in(db.names.size(), UINT32_MAX);
    std::vector<RepeatedName> repeated;
    for (uint32_t i = 0; i < db.defs.size(); ++i) {
        if (!active[i]) continue;
        const std::vector<Element>& elements = db.defs[i].elements;
        for (uint32_t j = 0; j < elements.size(); ++j) {
            if (elements[j].alter != 0) continue;
            uint32_t& seen = seen_in[elements[j].name.index];
            if (seen == i) repeated.push_back({DefId{i}, j});
            seen = i;
        }
    }
    return repeated;
}

// The diagnostics of the lines of `repeated_names`, and their names in
// `hier.dup_elements`. Returns the number of them on instance paths.
std::size_t dup_element_diags(const Database& db, Hier& hier, const std::vector<bool>& active,
                              std::vector<Diag>& diags) {
    const std::vector<RepeatedName> repeated = repeated_names(db, active);
    std::size_t rejected = 0;
    // The first line of each repeated name of one definition
    std::unordered_map<uint32_t, uint32_t> first_line;
    for (std::size_t first = 0, next = 0; first < repeated.size(); first = next) {
        const DefId id = repeated[first].def;
        const Def& d = db.def(id);
        first_line.clear();
        for (next = first; next < repeated.size() && repeated[next].def == id; ++next) {
            first_line.emplace(d.elements[repeated[next].elem].name.index, UINT32_MAX);
        }
        for (uint32_t j = 0; j < d.elements.size(); ++j) {
            if (d.elements[j].alter != 0) continue;
            auto found = first_line.find(d.elements[j].name.index);
            if (found != first_line.end() && found->second == UINT32_MAX) found->second = j;
        }
        const bool reached = on_path(hier, id);
        for (std::size_t k = first; k < next; ++k) {
            const Element& e = d.elements[repeated[k].elem];
            hier.dup_elements.emplace_back(id, e.name);
            // (with an `.if` block, the two lines can be in two branches)
            if (reached && !d.has_if) ++rejected;
            const Element& earlier = d.elements[first_line[e.name.index]];
            diags.push_back(dup_element_diag(db, id, e, earlier, reached));
        }
    }
    std::sort(hier.dup_elements.begin(), hier.dup_elements.end());
    hier.dup_elements.erase(std::unique(hier.dup_elements.begin(), hier.dup_elements.end()),
                            hier.dup_elements.end());
    return rejected;
}

} // namespace

Rejections check_hierarchy(const Database& db, Hier& hier, const Searched& s,
                           const LoadFacts& facts, bool infinite, std::vector<Diag>& diags) {
    Rejections counts;
    cycle_diags(db, s, infinite, diags);
    unresolved_diags(db, hier, s, counts, diags);
    counts.ports = port_diags(db, hier, s, diags);
    counts.m = m_diags(db, hier, s.defs.active, diags);
    counts.dups = dup_element_diags(db, hier, s.defs.active, diags);
    // The undefined names are checked only when the load read every
    // statement that can define one.
    const bool names = facts.errors == 0 && facts.protected_regions == 0;
    const FormCounts forms = check_forms(
        db, s.defs.active, names, [&](DefId def) { return on_path(hier, def); }, diags);
    counts.forms = forms.forms;
    counts.connect_ports = forms.connect_ports;
    counts.connect_ground = forms.connect_ground;
    counts.load_errors = facts.errors;
    counts.protected_regions = facts.protected_regions;
    return counts;
}

} // namespace spice::query
