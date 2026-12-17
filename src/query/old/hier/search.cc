#include "query/old/hier/search.h"

#include <algorithm>

#include "text/flat_map.h"

namespace spice::query::old {

namespace {

using std::uint32_t;
using std::uint64_t;

// A context longer than this has a map of the places of its definitions,
// and the lookups of its binds count toward the budget.
constexpr std::size_t kShortContext = 8;

// The lookup contexts: lists of definitions, nearest on the instance path
// first, each kept once. The empty context has id 0.
class Contexts {
  public:
    Contexts() : ends_(1, 0) {}

    // Adds `context` when new. `cells` counts toward the budget: 2 per
    // definition, 3 in a long context.
    uint32_t id(const std::vector<DefId>& context, std::size_t& cells);
    // Valid until the next call of `id`
    View<DefId> get(uint32_t id) const {
        const uint32_t start = id == 0 ? 0 : ends_[id - 1];
        return {cells_.data() + start, cells_.data() + ends_[id]};
    }
    // For a long context only. False when `def` is not in it.
    bool place_of(uint32_t id, DefId def, uint32_t& place) const {
        return places_.find(pair_key(id, def.index), place);
    }

  private:
    static uint64_t hash(View<DefId> context);
    void grow();

    std::vector<DefId> cells_; // the contexts, one after another
    std::vector<uint32_t> ends_; // by id: the end of the context in `cells_`
    // Open addressing with linear probing: a slot holds an id, or 0. The size
    // is a power of 2, at most half full.
    std::vector<uint32_t> slots_;
    FlatMap places_; // (id, definition) -> place, for long contexts
};

uint64_t Contexts::hash(View<DefId> context) {
    uint64_t hash = 0xcbf29ce484222325;
    for (DefId def : context) hash = (hash ^ def.index) * 0x100000001b3;
    return hash;
}

uint32_t Contexts::id(const std::vector<DefId>& context, std::size_t& cells) {
    if (context.empty()) return 0;
    if (2 * ends_.size() > slots_.size()) grow();
    const View<DefId> wanted{context.data(), context.data() + context.size()};
    const std::size_t mask = slots_.size() - 1;
    std::size_t at = hash(wanted) & mask;
    for (; slots_[at] != 0; at = (at + 1) & mask) {
        const View<DefId> kept = get(slots_[at]);
        if (std::equal(kept.begin(), kept.end(), wanted.begin(), wanted.end())) return slots_[at];
    }
    const uint32_t id = static_cast<uint32_t>(ends_.size());
    slots_[at] = id;
    cells_.insert(cells_.end(), context.begin(), context.end());
    ends_.push_back(static_cast<uint32_t>(cells_.size()));
    cells += 2 * context.size();
    if (context.size() > kShortContext) {
        cells += context.size();
        for (uint32_t k = 0; k < context.size(); ++k) {
            places_.insert(pair_key(id, context[k].index), k);
        }
    }
    return id;
}

void Contexts::grow() {
    slots_.assign(slots_.empty() ? 16 : 2 * slots_.size(), 0);
    const std::size_t mask = slots_.size() - 1;
    for (uint32_t id = 1; id < ends_.size(); ++id) {
        std::size_t at = hash(get(id)) & mask;
        while (slots_[at] != 0) at = (at + 1) & mask;
        slots_[at] = id;
    }
}

class Search {
  public:
    Search(const Database& db, Searched& found) : db_(db), s_(found) {}

    void run(std::size_t budget);

  private:
    void find_scopes();
    void search_root();
    void search_unreached();
    uint32_t text_context(DefId def);
    uint32_t node(DefId def, uint32_t context);
    uint32_t add_node(DefId def, uint32_t context);
    DefId bind(Sym callee, uint32_t chain);
    DefId nearest_nested(Sym callee, uint32_t chain);
    void expand(uint32_t n);
    void search_from(uint32_t start);
    void enter(uint32_t n);
    void back_edge(uint32_t target);

    const Database& db_;
    Searched& s_;
    // When false, the search from the root reads only the scopes it reaches
    // (`s_.nested_in`), and the imagined contexts read `all_nested_in_`.
    bool root_reaches_all_scopes_ = true;
    DefsByName all_nested_in_;
    Contexts contexts_;
    FlatMap bind_cache_; // (lookup chain, name) -> definition index
    std::vector<uint32_t> plain_node_; // by definition: its node of the empty context
    FlatMap context_node_;             // (definition, context) -> node
    std::vector<uint32_t> last_node_;  // by definition: the end of its node list
    std::vector<DefId> chain_; // reused by `expand`, so a known chain allocates nothing
    struct Frame {
        uint32_t node;
        uint32_t next_edge;
    };
    std::vector<Frame> stack_;
};

void Search::run(std::size_t budget) {
    const std::size_t n_defs = db_.defs.size();
    plain_node_.assign(n_defs, kNoNode);
    last_node_.assign(n_defs, kNoNode);
    s_.budget = budget != kDefaultBudget
                    ? budget
                    : 4 * (n_defs + s_.defs.x_lines.items.size()) + kBaseBudget;
    find_scopes();

    // The root first: its nodes are the ones on instance paths
    search_root();
    s_.reached_nodes = static_cast<uint32_t>(s_.nodes.size());
    // Then the imagined contexts, which read every scope. The cached binds
    // stay right: a bind reads the scopes of its chain only.
    if (!root_reaches_all_scopes_) {
        s_.nested_in = std::move(all_nested_in_);
        s_.hot = hot_defs(db_, s_.defs.x_lines, s_.nested_in);
    }
    search_unreached();
    find_reentries(s_);
}

// Sets the lookup scopes: `s_.scoped`, `s_.nested_in` and `s_.hot` for the
// search from the root.
void Search::find_scopes() {
    // A scope nests a definition whose name some X line calls: other nested
    // definitions change no lookup.
    std::vector<NamedDef> nested;
    for (const Def& d : db_.defs) {
        if (d.parent == kNoDef || d.alter != 0 || d.dup_of != kNoDef) continue;
        if (!s_.defs.called[d.name.index]) continue;
        nested.push_back({d.name, d.parent});
        s_.scoped[d.parent.index] = true;
    }
    // A scope on no instance path makes no definition hot on the paths.
    const std::vector<bool> reach = reach_by_name(db_, s_.defs);
    std::vector<NamedDef> on_paths;
    for (const NamedDef& scope : nested) {
        if (reach[scope.def.index]) on_paths.push_back(scope);
    }
    root_reaches_all_scopes_ = on_paths.size() == nested.size();
    if (!root_reaches_all_scopes_) all_nested_in_ = DefsByName(std::move(nested));
    s_.nested_in = DefsByName(std::move(on_paths));
    s_.hot = hot_defs(db_, s_.defs.x_lines, s_.nested_in);
}

void Search::search_root() {
    switch (db_.root.kind) {
    case Root::Kind::TopLevel:
        s_.root_node = node(kRoot, 0);
        break;
    case Root::Kind::Subckt:
        s_.root_node = node(db_.root.subckt, text_context(db_.root.subckt));
        break;
    case Root::Kind::None:
        return;
    }
    search_from(s_.root_node);
}

// Checks the definitions unreached from the root, each in a context of its
// own: with a `top`, the top level; then the uncalled ones; then the rest.
// Rules measured on HSPICE: golden/NOTES.md, "Subcircuit definitions and the
// `X` lookup".
void Search::search_unreached() {
    auto search_alone = [&](DefId def) {
        const uint32_t n = node(def, text_context(def));
        s_.alone[def.index] = true;
        search_from(n);
    };
    if (db_.root.kind == Root::Kind::Subckt && !s_.defs.x_lines.row(kRoot.index).empty()) {
        search_alone(kRoot);
    }
    for (bool uncalled_only : {true, false}) {
        for (uint32_t i = 1; i < db_.defs.size(); ++i) {
            if (!s_.defs.active[i] || s_.first_node[i] != kNoNode || s_.too_large) continue;
            if (uncalled_only && s_.defs.called[db_.defs[i].name.index]) continue;
            search_alone(DefId{i});
        }
    }
}

// The context of `def` as if instantiated inside its text parents, nearest
// first (empty at the top level)
uint32_t Search::text_context(DefId def) {
    std::vector<DefId> context;
    for (DefId at = db_.def(def).parent; at != kNoDef; at = db_.def(at).parent) {
        if (s_.scoped[at.index]) context.push_back(at);
    }
    return contexts_.id(context, s_.context_cells);
}

// Adds the node when new. A definition that is not hot binds the same way
// in every context, so it uses the empty one.
uint32_t Search::node(DefId def, uint32_t context) {
    if (!s_.hot[def.index]) context = 0;
    if (context == 0) {
        uint32_t& plain = plain_node_[def.index];
        if (plain == kNoNode) plain = add_node(def, 0);
        return plain;
    }
    uint32_t found = 0;
    if (context_node_.find(pair_key(def.index, context), found)) return found;
    const uint32_t added = add_node(def, context);
    context_node_.insert(pair_key(def.index, context), added);
    return added;
}

uint32_t Search::add_node(DefId def, uint32_t context) {
    const uint32_t id = static_cast<uint32_t>(s_.nodes.size());
    HierNode node;
    node.def = def;
    s_.nodes.push_back(node);
    NodeState state;
    state.context = context;
    s_.state.push_back(state);
    uint32_t& last = last_node_[def.index];
    if (last == kNoNode) {
        s_.first_node[def.index] = id;
    } else {
        s_.nodes[last].next = id;
    }
    last = id;
    return id;
}

// The first `callee` nested in a definition of the context `chain`, else
// the top-level one, else kNoDef. Names that some scope nests are cached.
DefId Search::bind(Sym callee, uint32_t chain) {
    if (chain == 0 || !s_.nested_in.has(callee)) return db_.def_named(kRoot, callee);
    DefId bound;
    if (bind_cache_.find(pair_key(chain, callee.index), bound.index)) return bound;
    bound = nearest_nested(callee, chain);
    if (bound == kNoDef) bound = db_.def_named(kRoot, callee);
    bind_cache_.insert(pair_key(chain, callee.index), bound.index);
    return bound;
}

// `callee` in the nearest scope of `chain` that nests one, or kNoDef.
//
// Two reads find it: the context from its nearest scope, which stops at the
// first scope that nests `callee`; or the place in the context of each scope
// that nests `callee` (`s_.nested_in`), which must read them all. A context
// can be deep and a name nested in many scopes, so a long context takes a
// step of each read in turn: the first to end gives the answer, at most
// twice the cheaper read. These steps count toward the budget.
DefId Search::nearest_nested(Sym callee, uint32_t chain) {
    const View<DefId> context = contexts_.get(chain);
    if (context.size() <= kShortContext) {
        for (DefId scope : context) {
            const DefId nested = db_.def_named(scope, callee);
            if (nested != kNoDef) return nested;
        }
        return kNoDef;
    }
    const View<NamedDef> scopes = s_.nested_in.of(callee);
    const std::size_t steps = std::min(context.size(), scopes.size());
    DefId nearest = kNoDef;
    uint32_t nearest_place = UINT32_MAX;
    for (std::size_t k = 0; k < steps; ++k) {
        ++s_.bind_steps;
        const DefId nested = db_.def_named(context[k], callee);
        if (nested != kNoDef) return nested;

        ++s_.bind_steps;
        uint32_t place = 0;
        if (contexts_.place_of(chain, scopes[k].def, place) && place < nearest_place) {
            nearest = scopes[k].def;
            nearest_place = place;
        }
    }
    // The context read to its end: none of its scopes nests `callee`
    if (steps < scopes.size()) return kNoDef;
    return nearest == kNoDef ? kNoDef : db_.def_named(nearest, callee);
}

// Makes the edges of `n`: the bindings of its X lines
void Search::expand(uint32_t n) {
    const DefId def = s_.nodes[n].def;
    // The lookup chain, also the context of the instances made: `def` (when
    // a scope), then the context of `n`, each definition once. A definition
    // that is not hot keeps its context, the empty one.
    uint32_t chain = s_.state[n].context;
    if (s_.scoped[def.index] && s_.hot[def.index]) {
        chain_.assign(1, def);
        for (DefId outer : contexts_.get(chain)) {
            if (outer != def) chain_.push_back(outer);
        }
        chain = contexts_.id(chain_, s_.context_cells);
    }
    const uint32_t first_edge = static_cast<uint32_t>(s_.edges.size());
    const std::vector<Element>& elements = db_.def(def).elements;
    for (uint32_t j : s_.defs.x_lines.row(def.index)) {
        const Sym callee = elements[j].callee;
        const DefId bound = callee == kNoSym ? kNoDef : bind(callee, chain);
        HierEdge edge;
        edge.target = bound == kNoDef ? kNoNode : node(bound, chain);
        edge.elem = j;
        if (edge.target == kNoNode) s_.unbound.push_back({n, j});
        s_.edges.push_back(edge);
    }
    s_.nodes[n].edges = Range32{first_edge, static_cast<uint32_t>(s_.edges.size())};
    if (s_.used() > s_.budget) s_.too_large = true;
}

// Depth-first, with no recursion: a hierarchy can be deep
void Search::search_from(uint32_t start) {
    if (s_.state[start].visit != NodeState::Visit::New || s_.too_large) return;
    stack_.clear();
    enter(start);
    while (!stack_.empty() && !s_.too_large) {
        Frame& top = stack_.back();
        if (top.next_edge == s_.nodes[top.node].edges.end) {
            s_.state[top.node].visit = NodeState::Visit::Done;
            s_.post.push_back(top.node);
            stack_.pop_back();
            continue;
        }
        const uint32_t target = s_.edges[top.next_edge++].target;
        if (target == kNoNode) continue;
        switch (s_.state[target].visit) {
        case NodeState::Visit::New: enter(target); break;
        case NodeState::Visit::OnStack: back_edge(target); break;
        case NodeState::Visit::Done: break;
        }
    }
}

void Search::enter(uint32_t n) {
    expand(n);
    s_.state[n].visit = NodeState::Visit::OnStack;
    s_.state[n].stack_pos = static_cast<uint32_t>(stack_.size());
    stack_.push_back({n, s_.nodes[n].edges.start});
}

// The edge just taken from the top of the stack goes to `target`, which is
// on the stack: a cycle.
void Search::back_edge(uint32_t target) {
    s_.state[target].cyclic = true;
    const std::size_t from = s_.state[target].stack_pos;
    if (!s_.cycles.may_report(stack_.size() - from)) return;
    std::vector<CycleStep> steps;
    steps.reserve(stack_.size() - from);
    for (std::size_t k = from; k < stack_.size(); ++k) {
        steps.push_back({s_.nodes[stack_[k].node].def, s_.edges[stack_[k].next_edge - 1].elem});
    }
    s_.cycles.report(std::move(steps), target);
}

} // namespace

bool CycleLog::may_report(std::size_t steps) {
    steps_ += steps;
    if (cycles.size() >= kMaxCycles || steps_ > kMaxCycleSteps) {
        more = true;
        return false;
    }
    return true;
}

void CycleLog::report(std::vector<CycleStep> steps, std::uint32_t first) {
    std::vector<DefId> defs;
    defs.reserve(steps.size());
    for (const CycleStep& step : steps) defs.push_back(step.def);
    std::sort(defs.begin(), defs.end());
    defs.erase(std::unique(defs.begin(), defs.end()), defs.end());
    if (def_sets_.insert(std::move(defs)).second) cycles.push_back({std::move(steps), first});
}

void search(const Database& db, std::size_t budget, Searched& found) {
    Search(db, found).run(budget);
}

} // namespace spice::query::old
