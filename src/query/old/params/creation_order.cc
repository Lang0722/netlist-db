#include "query/old/params/creation_order.h"

#include <algorithm>

#include "text/chars.h"

namespace spice::query::old {

namespace {

// The X-line indices of an instance against `before`, as far as they go
enum class Order : std::uint8_t { Less, Equal, Greater };

Order compare(std::uint32_t a, std::uint32_t b) {
    return a < b ? Order::Less : a == b ? Order::Equal : Order::Greater;
}

// One instance that the walk reached
struct Step {
    std::uint32_t node = 0;   // of the hierarchy graph
    std::uint32_t parent = 0; // the step of its parent
    std::uint32_t elem = 0;   // the X line that makes it
    Order order = Order::Equal;
};

// The instance that `line` makes in the instance of `steps[parent]`;
// `steps[0]` is the root.
First instance_of(const Database& db, const std::vector<Step>& steps, std::uint32_t parent,
                  ElemAt line) {
    First first;
    first.lines.push_back(line);
    for (std::uint32_t at = parent; at != 0; at = steps[at].parent) {
        const Step& step = steps[at];
        first.lines.push_back({db.hier.nodes[steps[step.parent].node].def, step.elem});
    }
    std::reverse(first.lines.begin(), first.lines.end());
    for (ElemAt x : first.lines) {
        if (!first.path.empty()) first.path += '.';
        first.path += ascii_lower(db.name(db.def(x.holder).elements[x.elem].name));
    }
    return first;
}

} // namespace

WalkOutcome first_instance(const Database& db,
                           const std::optional<std::vector<std::uint32_t>>& before,
                           const std::vector<DefId>& hidden, const EvaluatesText& evaluates,
                           Budget& budget, Reached& reached) {
    const Hier& hier = db.hier;
    ++reached.walks;
    if (reached.by_node.size() != hier.nodes.size()) {
        if (budget.sticky_over(hier.nodes.size() / 64)) return {WalkOutcome::Kind::TooLarge, {}};
        reached.by_node.assign(hier.nodes.size(), 0);
    }
    reached.by_node[0] = reached.walks;

    const bool ordered = before.has_value();
    std::vector<Step> steps(1);          // the root first
    std::vector<std::uint32_t> level{0}; // the steps at `depth - 1`
    for (std::size_t depth = 1; !level.empty() && (!ordered || depth <= before->size());
         ++depth) {
        // `last`: the depth of the instance of `before`; `wanted`: its X line there
        const bool last = ordered && depth == before->size();
        const std::uint32_t wanted = ordered ? (*before)[depth - 1] : 0;
        std::vector<std::uint32_t> next;
        for (const std::uint32_t at : level) {
            const Step step = steps[at]; // a copy: `steps` grows below
            const HierNode& node = hier.nodes[step.node];
            for (std::uint32_t e = node.edges.start; e < node.edges.end; ++e) {
                const HierEdge& edge = hier.edges[e];
                Order order = step.order;
                if (ordered && order == Order::Equal) order = compare(edge.elem, wanted);
                // at the depth of `before`, the rest are created after it
                if (last && order != Order::Less) return {WalkOutcome::Kind::None, {}};
                if (budget.sticky_over(1)) return {WalkOutcome::Kind::TooLarge, {}};
                if (edge.target == kNoNode) continue; // no visible definition
                const DefId target = hier.nodes[edge.target].def;
                if (std::binary_search(hidden.begin(), hidden.end(), target)) continue;
                const ElemAt line{node.def, edge.elem};
                switch (evaluates(line, target)) {
                case Evaluates::OverBudget: return {WalkOutcome::Kind::TooLarge, {}};
                case Evaluates::Yes:
                    return {WalkOutcome::Kind::First, instance_of(db, steps, at, line)};
                case Evaluates::No: break;
                }
                if (!last && reached.by_node[edge.target] != reached.walks) {
                    reached.by_node[edge.target] = reached.walks;
                    next.push_back(static_cast<std::uint32_t>(steps.size()));
                    steps.push_back({edge.target, at, edge.elem, order});
                }
            }
        }
        level = std::move(next);
    }
    return {WalkOutcome::Kind::None, {}};
}

} // namespace spice::query::old
