#include "query/hier/search.h"

#include <algorithm>

#include "query/flat_map.h"

namespace spice::query {

namespace {

using std::uint32_t;
using std::uint64_t;

// A context longer than this has a map of the places of its definitions,
// and the lookups of its binds count toward the budget.
constexpr std::size_t kShortContext = 8;

// The lookup contexts: lists of definitions, the nearest on the instance
// path first. Each list is kept once, and all of them one after another
// in one array. The id of the empty context is 0.
class Contexts {
  public:
    Contexts() : ends_(1, 0) {}

    // The id of `context`, which is added when it is new. `cells` counts
    // what it adds toward the budget of the search: 2 entries for each
    // definition, and 3 in a long context.
    uint32_t id(const std::vector<DefId>& context, std::size_t& cells);
    // The context `id`. It is valid until the next call of `id`.
    View<DefId> get(uint32_t id) const {
        const uint32_t start = id == 0 ? 0 : ends_[id - 1];
        return {cells_.data() + start, cells_.data() + ends_[id]};
    }
    // Sets `place` to the place of `def` in the long context `id`. False
    // when it is not in it.
    bool place_of(uint32_t id, DefId def, uint32_t& place) const {
        return places_.find(pair_key(id, def.index), place);
    }

  private:
    static uint64_t hash(View<DefId> context);
    void grow();

    std::vector<DefId> cells_; // the contexts, one after another
    // By id: where the context ends in `cells_`. It starts where the one
    // before it ends.
    std::vector<uint32_t> ends_;
    // An open hash table of the contexts: a slot holds an id, or 0. A
    // context is looked for from the slot of its hash on, slot by slot.
    // The size is a power of 2 and at most half of the slots are used.
    std::vector<uint32_t> slots_;
    // The place of each definition of a long context, by (id, definition)
    FlatMap places_;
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

// One search: it fills a Searched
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
    // The definitions that nest a called name, when the root cannot
    // reach all of them: the searches from the root read only the ones
    // that it can reach (`s_.nested_in`), and the imagined contexts read
    // all of these.
    bool root_reaches_all_scopes_ = true;
    DefsByName all_nested_in_;
    Contexts contexts_;
    // The definition (its index) that (lookup chain, name) binds to, for
    // the names that some definition nests
    FlatMap bind_cache_;
    // The nodes of each definition: the one with the empty context by
    // definition, the others by (definition, context), and the last one
    // of its list
    std::vector<uint32_t> plain_node_;
    FlatMap context_node_;
    std::vector<uint32_t> last_node_;
    // The lookup chain that `expand` is making: kept between the calls,
    // so that a chain that is not new allocates nothing
    std::vector<DefId> chain_;
    // The search stack: a node and its next edge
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
    // Then the imagined contexts, which read every scope. The binds
    // cached so far stay right: a bind reads the scopes of its chain only.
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
    // A definition is a lookup scope when it nests a definition whose
    // name some X line calls: the other nested definitions change no
    // lookup.
    std::vector<NamedDef> nested;
    for (const Def& d : db_.defs) {
        if (d.parent == kNoDef || d.alter != 0 || d.dup_of != kNoDef) continue;
        if (!s_.defs.called[d.name.index]) continue;
        nested.push_back({d.name, d.parent});
        s_.scoped[d.parent.index] = true;
    }
    // The instance paths from the root have only the scopes that they
    // can reach in their contexts, so a scope on no instance path makes
    // no definition hot there.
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

// Searches from the root of the instance paths, if there is one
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

// Checks the definitions that no instance path from the root reaches,
// each in a context of its own: with a `top`, the top level; then the
// active definitions with no node yet whose name no X line calls (and
// the definitions below them); then those that no check reached yet (in
// a call cycle, or called only by a name that binds elsewhere).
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

// The context of `def` from the definitions that it is written inside: as
// if it were instantiated inside an instance of its text parent, inside
// one of the parent of that, and so on (a definition of the top level:
// the empty context).
uint32_t Search::text_context(DefId def) {
    std::vector<DefId> context;
    for (DefId at = db_.def(def).parent; at != kNoDef; at = db_.def(at).parent) {
        if (s_.scoped[at.index]) context.push_back(at);
    }
    return contexts_.id(context, s_.context_cells);
}

// The node (`def`, `context`), which is added when it is new. A
// definition that is not hot binds the same way in every context: its
// context is the empty one.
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

// Adds the node (`def`, `context`) at the end of the list of the nodes of
// `def`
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

// The definition that an X line which calls `callee` binds to with the
// lookup chain `chain` (the id of a context): the first definition of
// that name nested in a definition of the chain, else the one of the top
// level; kNoDef when there is none. A name that no scope nests needs one
// lookup; the others are cached.
DefId Search::bind(Sym callee, uint32_t chain) {
    if (chain == 0 || !s_.nested_in.has(callee)) return db_.def_named(kRoot, callee);
    DefId bound;
    if (bind_cache_.find(pair_key(chain, callee.index), bound.index)) return bound;
    bound = nearest_nested(callee, chain);
    if (bound == kNoDef) bound = db_.def_named(kRoot, callee);
    bind_cache_.insert(pair_key(chain, callee.index), bound.index);
    return bound;
}

// The definition named `callee` in the nearest scope of the context
// `chain` that nests one, or kNoDef.
//
// A long context is read from its nearest scope, in turn with the place
// in the context of each scope that nests the name, until one of the two
// lists ends: so a bind costs at most twice the shorter of the two reads.
// These lookups count toward the budget.
DefId Search::nearest_nested(Sym callee, uint32_t chain) {
    const View<DefId> context = contexts_.get(chain);
    if (context.size() <= kShortContext) {
        for (DefId scope : context) {
            DefId nested = db_.def_named(scope, callee);
            if (nested != kNoDef) return nested;
        }
        return kNoDef;
    }
    const View<NamedDef> scopes = s_.nested_in.of(callee);
    DefId nearest = kNoDef; // the scope of `scopes` read so far that is nearest in the context
    uint32_t nearest_place = UINT32_MAX;
    for (std::size_t k = 0; k < context.size(); ++k) {
        ++s_.bind_steps;
        DefId nested = db_.def_named(context[k], callee);
        if (nested != kNoDef) return nested;
        if (k >= scopes.size()) continue;
        ++s_.bind_steps;
        uint32_t place = 0;
        if (contexts_.place_of(chain, scopes[k].def, place) && place < nearest_place) {
            nearest = scopes[k].def;
            nearest_place = place;
        }
        if (k + 1 == scopes.size()) {
            return nearest == kNoDef ? kNoDef : db_.def_named(nearest, callee);
        }
    }
    return kNoDef;
}

// Binds the X lines of the node `n`: its edges
void Search::expand(uint32_t n) {
    const DefId def = s_.nodes[n].def;
    // The lookup chain of the X lines of `def`, which is also the context
    // of the instances that they make: `def` (when it is a scope), then
    // the context of `n`, each definition once. A definition that is not
    // hot calls no nested name: its chain is its context, the empty one.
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

// A depth-first search from the node `start` (with no recursion: a
// hierarchy can be deep). It binds the nodes that it reaches, finds the
// cycles, and records the order in which it finishes the nodes.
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

// The edge just taken from the top of the stack goes to the node
// `target`, which is on the stack: a cycle.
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

} // namespace spice::query
