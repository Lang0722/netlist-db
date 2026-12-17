// The check for a definition instantiated inside an instance of itself
// through nodes of different contexts.
//
// A path between two nodes of one definition is a closed walk in the graph
// of the definitions, so it stays in one strongly connected component. A
// component whose definitions have one node each is a cycle of nodes, which
// the search already reported. So only components with a definition of
// several nodes are checked, with a bit set per node of the definitions it
// reaches. With no lookup scope, every definition has one node: nothing to do.
#include <algorithm>

#include "query/old/hier/search.h"

namespace spice::query::old {

namespace {

using std::uint32_t;
using std::uint64_t;

// By definition: the definitions that the edges of its nodes go to
Rows def_graph(const Searched& s) {
    Rows graph;
    for (uint32_t first : s.first_node) {
        for (uint32_t n = first; n != kNoNode; n = s.nodes[n].next) {
            for (uint32_t e = s.nodes[n].edges.start; e < s.nodes[n].edges.end; ++e) {
                const uint32_t target = s.edges[e].target;
                if (target != kNoNode) graph.items.push_back(s.nodes[target].def.index);
            }
        }
        graph.end_row();
    }
    return graph;
}

// Tarjan, with no recursion: the component of each vertex, from 0
std::vector<uint32_t> components(const Rows& graph) {
    const uint32_t kNone = UINT32_MAX;
    const std::size_t n = graph.rows();
    std::vector<uint32_t> index(n, kNone);
    std::vector<uint32_t> low(n);
    std::vector<bool> on_stack(n);
    std::vector<uint32_t> component(n, kNone);
    std::vector<uint32_t> stack;
    struct Call {
        uint32_t vertex;
        uint32_t next_edge;
    };
    std::vector<Call> calls;
    uint32_t next_index = 0;
    uint32_t n_components = 0;
    auto visit = [&](uint32_t v) {
        index[v] = low[v] = next_index++;
        stack.push_back(v);
        on_stack[v] = true;
        calls.push_back({v, graph.start[v]});
    };
    for (uint32_t root = 0; root < n; ++root) {
        if (index[root] != kNone) continue;
        visit(root);
        while (!calls.empty()) {
            const uint32_t v = calls.back().vertex;
            if (calls.back().next_edge < graph.start[v + 1]) {
                const uint32_t w = graph.items[calls.back().next_edge++];
                if (index[w] == kNone) {
                    visit(w);
                } else if (on_stack[w]) {
                    low[v] = std::min(low[v], index[w]);
                }
                continue;
            }
            calls.pop_back();
            if (!calls.empty()) {
                const uint32_t parent = calls.back().vertex;
                low[parent] = std::min(low[parent], low[v]);
            }
            if (low[v] != index[v]) continue;
            // `v` is the root of its component: pop the component
            for (;;) {
                const uint32_t w = stack.back();
                stack.pop_back();
                on_stack[w] = false;
                component[w] = n_components;
                if (w == v) break;
            }
            ++n_components;
        }
    }
    return component;
}

// By component: it holds a definition of several nodes (`def_nodes`, by
// definition), and more than one definition or one that calls itself.
std::vector<bool> components_to_check(const Rows& graph, const std::vector<uint32_t>& component,
                                      const std::vector<uint32_t>& def_nodes) {
    uint32_t n_components = 0;
    for (uint32_t c : component) n_components = std::max(n_components, c + 1);
    std::vector<uint32_t> size(n_components);
    std::vector<bool> several_nodes(n_components);
    std::vector<bool> self_call(n_components);
    for (uint32_t d = 0; d < graph.rows(); ++d) {
        const uint32_t c = component[d];
        ++size[c];
        if (def_nodes[d] > 1) several_nodes[c] = true;
        for (uint32_t callee : graph.row(d)) {
            if (callee == d) self_call[c] = true;
        }
    }
    std::vector<bool> check(n_components);
    for (uint32_t c = 0; c < n_components; ++c) {
        check[c] = several_nodes[c] && (size[c] > 1 || self_call[c]);
    }
    return check;
}

// The definitions of its component that each node to check reaches
struct ReachSets {
    static constexpr uint32_t kNotChecked = UINT32_MAX;

    std::vector<uint32_t> bit;     // by definition of a checked component
    std::vector<uint32_t> bits_of; // by component
    std::vector<uint32_t> slot;    // by node: the start of its set in `sets`, or kNotChecked
    std::vector<uint64_t> sets;
    std::vector<uint32_t> post_pos; // by node: its place in finish order

    std::size_t words(uint32_t c) const { return (bits_of[c] + 63) / 64; }
    bool has(uint32_t n, uint32_t b) const { return (sets[slot[n] + b / 64] >> (b % 64)) & 1; }
    // `n` is a node of `def` that reaches another node of `def`
    bool reenters(uint32_t n, DefId def) const {
        return slot[n] != kNotChecked && has(n, bit[def.index]);
    }
};

// False when there is nothing to check, or the sets do not fit in the
// budget: then the analysis stops.
bool reach_sets(Searched& s, const std::vector<uint32_t>& component,
                const std::vector<bool>& check, ReachSets& sets) {
    const std::size_t n_defs = s.first_node.size();
    sets.bit.assign(n_defs, 0);
    sets.bits_of.assign(check.size(), 0);
    for (std::size_t d = 0; d < n_defs; ++d) {
        const uint32_t c = component[d];
        if (check[c]) sets.bit[d] = sets.bits_of[c]++;
    }
    sets.slot.assign(s.nodes.size(), ReachSets::kNotChecked);
    std::size_t total = 0;
    for (std::size_t n = 0; n < s.nodes.size(); ++n) {
        const uint32_t c = component[s.nodes[n].def.index];
        if (!check[c]) continue;
        sets.slot[n] = static_cast<uint32_t>(total);
        total += sets.words(c);
    }
    if (total == 0) return false;
    if (s.used() + total > s.budget || total >= ReachSets::kNotChecked) {
        s.too_large = true;
        return false;
    }
    sets.sets.assign(total, 0);
    sets.post_pos.assign(s.nodes.size(), 0);
    for (uint32_t k = 0; k < s.post.size(); ++k) sets.post_pos[s.post[k]] = k;

    // In finish order: a node after its targets (but for the edges that close
    // a cycle)
    for (uint32_t n : s.post) {
        if (sets.slot[n] == ReachSets::kNotChecked) continue;
        const uint32_t c = component[s.nodes[n].def.index];
        const std::size_t at = sets.slot[n];
        const std::size_t words = sets.words(c);
        for (uint32_t e = s.nodes[n].edges.start; e < s.nodes[n].edges.end; ++e) {
            const uint32_t t = s.edges[e].target;
            if (t == kNoNode || component[s.nodes[t].def.index] != c) continue;
            const uint32_t b = sets.bit[s.nodes[t].def.index];
            sets.sets[at + b / 64] |= uint64_t{1} << (b % 64);
            // (a target finished later, in a cycle of nodes, has all words 0)
            if (t == n) continue;
            const std::size_t from = sets.slot[t];
            for (std::size_t k = 0; k < words; ++k) sets.sets[at + k] |= sets.sets[from + k];
        }
    }
    return true;
}

// A path from `n` to another node of its definition: each step goes to a
// node finished earlier that reaches one.
std::vector<CycleStep> reentry_path(const Searched& s, uint32_t n, const ReachSets& sets,
                                    const std::vector<uint32_t>& component) {
    const DefId def = s.nodes[n].def;
    const uint32_t bit = sets.bit[def.index];
    const uint32_t c = component[def.index];
    std::vector<CycleStep> steps;
    for (uint32_t at = n;;) {
        const Range32 edges = s.nodes[at].edges;
        // the edge that ends the path, else the first edge that goes on
        const HierEdge* last = nullptr;
        const HierEdge* onward = nullptr;
        for (uint32_t e = edges.start; e < edges.end; ++e) {
            const HierEdge& edge = s.edges[e];
            const uint32_t t = edge.target;
            if (t == kNoNode || component[s.nodes[t].def.index] != c) continue;
            if (s.nodes[t].def == def) {
                last = &edge;
                break;
            }
            if (!onward && sets.post_pos[t] < sets.post_pos[at] && sets.has(t, bit)) {
                onward = &edge;
            }
        }
        const HierEdge& taken = last ? *last : *onward; // (the set of a node comes from its edges)
        steps.push_back({s.nodes[at].def, taken.elem});
        if (last) return steps;
        at = taken.target;
    }
}

} // namespace

void find_reentries(Searched& s) {
    if (s.too_large) return;
    std::vector<uint32_t> def_nodes(s.first_node.size());
    for (const HierNode& node : s.nodes) ++def_nodes[node.def.index];
    if (std::all_of(def_nodes.begin(), def_nodes.end(), [](uint32_t n) { return n <= 1; })) {
        return;
    }
    const Rows graph = def_graph(s);
    const std::vector<uint32_t> component = components(graph);
    const std::vector<bool> check = components_to_check(graph, component, def_nodes);
    ReachSets sets;
    if (!reach_sets(s, component, check, sets)) return;
    for (uint32_t n : s.post) {
        if (!sets.reenters(n, s.nodes[n].def)) continue;
        s.state[n].cyclic = true;
        if (s.cycles.more) continue;
        std::vector<CycleStep> steps = reentry_path(s, n, sets, component);
        if (s.cycles.may_report(steps.size())) s.cycles.report(std::move(steps), n);
    }
}

} // namespace spice::query::old
