#include "query/params/creation_order.h"

#include <algorithm>

#include "text/chars.h"

namespace spice::query {

namespace {

// How the X-line indices of an instance compare with those of the
// instance of `Until::before`, as far as they go
enum class Order : std::uint8_t { Less, Equal, Greater };

// One instance that the walk reached
struct Step {
    std::uint32_t node = 0; // its node of the hierarchy graph
    std::uint32_t prev = 0; // the step of its parent
    std::uint32_t elem = 0; // the index of the X line that makes it
    Order order = Order::Equal;
};

constexpr std::uint32_t kRootStep = 0;

class CreationWalk {
  public:
    CreationWalk(const Database& db, const Until& until, const std::vector<DefId>& hidden,
                 const EvaluatesText& evaluates, Budget& budget, Reached& reached)
        : db_(db), until_(until), hidden_(hidden), evaluates_(evaluates), budget_(budget),
          reached_(reached) {}

    WalkOutcome run() {
        if (!start()) return {WalkOutcome::Kind::TooLarge, {}};
        steps_.push_back(Step{});
        std::vector<std::uint32_t> level_steps{kRootStep};
        std::size_t depth = 0;
        while (!level_steps.empty() && goes_below(depth)) {
            ++depth;
            if (level(level_steps, depth)) return std::move(outcome_);
        }
        return {WalkOutcome::Kind::None, {}};
    }

  private:
    // Starts the walk: only the root node is reached. False when the
    // budget of the call cannot pay for a new list of the nodes.
    bool start() {
        const std::size_t nodes = db_.hier.nodes.size();
        ++reached_.walks;
        if (reached_.by_node.size() != nodes) {
            if (budget_.sticky_over(nodes / 64)) return false;
            reached_.by_node.assign(nodes, 0);
        }
        reached_.by_node[0] = reached_.walks;
        return true;
    }

    bool goes_below(std::size_t depth) const {
        return !until_.has_before || depth < until_.before.size();
    }

    Order order_of(const Step& parent, std::uint32_t elem, std::size_t depth) const {
        if (!until_.has_before || parent.order != Order::Equal) return parent.order;
        const std::uint32_t wanted = until_.before[depth - 1];
        return elem < wanted ? Order::Less : elem == wanted ? Order::Equal : Order::Greater;
    }

    // Reads the X lines of the instances `level_steps`, at the depth
    // `depth - 1`, and replaces them by the steps of the instances at
    // `depth` that the walk goes on with. True when the walk ends here,
    // with `outcome_`.
    bool level(std::vector<std::uint32_t>& level_steps, std::size_t depth) {
        const Hier& hier = db_.hier;
        const bool last = until_.has_before && depth == until_.before.size();
        std::vector<std::uint32_t> next;
        for (std::uint32_t si : level_steps) {
            const Step step = steps_[si];
            const HierNode& node = hier.nodes[step.node];
            for (std::uint32_t e = node.edges.start; e < node.edges.end; ++e) {
                const HierEdge& edge = hier.edges[e];
                const Order order = order_of(step, edge.elem, depth);
                // as deep as the instance of `until`: the instances from
                // here on come after it
                if (last && order != Order::Less) return ends(WalkOutcome::Kind::None);
                if (budget_.sticky_over(1)) return ends(WalkOutcome::Kind::TooLarge);
                if (edge.target == kNoNode) continue; // no visible definition
                const DefId target = hier.nodes[edge.target].def;
                if (std::binary_search(hidden_.begin(), hidden_.end(), target)) continue;
                const ElemAt line{node.def, edge.elem};
                switch (evaluates_(line, target)) {
                case Evaluates::OverBudget: return ends(WalkOutcome::Kind::TooLarge);
                case Evaluates::Yes:
                    outcome_.first = instance_of(si, line);
                    return ends(WalkOutcome::Kind::First);
                case Evaluates::No: break;
                }
                if (!last && reached_.by_node[edge.target] != reached_.walks) {
                    reached_.by_node[edge.target] = reached_.walks;
                    next.push_back(static_cast<std::uint32_t>(steps_.size()));
                    steps_.push_back({edge.target, si, edge.elem, order});
                }
            }
        }
        level_steps = std::move(next);
        return false;
    }

    bool ends(WalkOutcome::Kind kind) {
        outcome_.kind = kind;
        return true;
    }

    // The instance that the X line `line` makes in the instance of the
    // step `at`
    First instance_of(std::uint32_t at, ElemAt line) const {
        First first;
        first.lines.push_back(line);
        while (at != kRootStep) {
            const Step& step = steps_[at];
            first.lines.push_back({db_.hier.nodes[steps_[step.prev].node].def, step.elem});
            at = step.prev;
        }
        std::reverse(first.lines.begin(), first.lines.end());
        for (ElemAt x : first.lines) {
            if (!first.path.empty()) first.path += '.';
            first.path += ascii_lower(db_.name(db_.def(x.holder).elements[x.elem].name));
        }
        return first;
    }

    const Database& db_;
    const Until& until_;
    const std::vector<DefId>& hidden_;
    const EvaluatesText& evaluates_;
    Budget& budget_;
    Reached& reached_;
    std::vector<Step> steps_; // the instances reached so far, the root first
    WalkOutcome outcome_;
};

} // namespace

WalkOutcome first_instance(const Database& db, const Until& until,
                           const std::vector<DefId>& hidden, const EvaluatesText& evaluates,
                           Budget& budget, Reached& reached) {
    return CreationWalk(db, until, hidden, evaluates, budget, reached).run();
}

} // namespace spice::query
