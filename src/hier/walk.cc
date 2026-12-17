// The walk down the hierarchy: the levels it makes and the lines it reads.
#include "hier/walk.h"

#include <utility>

namespace spice {

using std::string_view;

HierarchyWalk::HierarchyWalk(const Netlist& netlist)
    : netlist_(netlist), top_(top_level(netlist)), order_(netlist, top_.scope.parhier()),
      selector_(netlist.top, top_.active.branches) {
    if (order_.any()) top_.scope.set_creation_order(&order_);
}

HierarchyWalk::~HierarchyWalk() = default;

bool HierarchyWalk::follows(const ElementLine&, const SubcktDef&, const ParamScope*) {
    return true;
}

void HierarchyWalk::subckt_line(const ElementLine&, const SubcktDef*) {}

const SubcktDef* HierarchyWalk::top_subckt(string_view name) const {
    InstancePath top{PathLevel{&top_.scope, &netlist_.top, &top_.active.branches}};
    return find_subckt(top, name);
}

bool HierarchyWalk::run(string_view subckt) {
    if (subckt.empty()) {
        run(nullptr);
        return true;
    }
    const SubcktDef* def = top_subckt(subckt);
    if (def == nullptr) return false;
    run(def);
    return true;
}

void HierarchyWalk::run(const SubcktDef* root) {
    PathLevel top{&top_.scope, &netlist_.top, &top_.active.branches};
    selector_.enter(top);
    path_.assign(1, top);
    expanding_.clear();
    stopped_ = false;
    if (root == nullptr) {
        enter(nullptr, nullptr);
        level(top_.active);
        leave(nullptr);
        return;
    }
    start(*root, text_parents(*root), 0);
}

// The text parents of `root` from `parents[k]` on, each an instance with its
// defaults, so that the lines of `root` see their definitions and
// parameters; then `root`.
void HierarchyWalk::start(const SubcktDef& root, const std::vector<const SubcktDef*>& parents,
                          std::size_t k) {
    ActiveBranches active;
    if (k == parents.size()) {
        ParamScope child = instance_scope(scope(), root, nullptr, active);
        instance(nullptr, root, child, active);
        return;
    }
    ParamScope parent = instance_scope(scope(), *parents[k], nullptr, active);
    PathLevel level{&parent, &parents[k]->body, &active.branches};
    selector_.enter(level);
    path_.push_back(level);
    expanding_.push_back(parents[k]);
    start(root, parents, k + 1);
    expanding_.pop_back();
    path_.pop_back();
}

void HierarchyWalk::instance(const ElementLine* line, const SubcktDef& def, ParamScope& scope,
                             ActiveBranches& active) {
    PathLevel new_level{&scope, &def.body, &active.branches};
    selector_.enter(new_level);
    path_.push_back(new_level);
    expanding_.push_back(&def);
    enter(line, &def);
    level(active);
    leave(line);
    expanding_.pop_back();
    path_.pop_back();
}

void HierarchyWalk::level(const ActiveBranches& active) {
    const Level& level = *path_.back().level;
    for (const ConditionError& e : active.errors) {
        SelectError error;
        error.kind = SelectError::Kind::Condition;
        error.name.assign(e.condition);
        error.error = e.error;
        problem("if", "", std::move(error));
    }
    auto read = [&](const ElementLine& line) {
        if (line.kind() == RecordKind::SubcktCall) {
            subckt_call(line);
        } else {
            element(line);
        }
    };
    if (level.blocks.empty()) {
        for (const ElementLine& line : level.elements) {
            if (stopped_) return;
            read(line);
        }
    } else {
        for (const ElementLine* line :
             in_order(level, active.branches, &Level::elements, &BlockPlace::elements)) {
            if (stopped_) return;
            read(*line);
        }
    }
}

void HierarchyWalk::subckt_call(const ElementLine& line) {
    const SubcktCall& x = line.subckt_call();
    string_view subckt = line.text(x.subckt);
    const SubcktDef* def = find_subckt(path_, subckt);
    subckt_line(line, def);
    SelectError error;
    if (!can_follow(x, def, expanding_, error)) {
        error.name.assign(def != nullptr ? def->name() : subckt);
        problem(line.text(x.name), subckt, std::move(error));
        return;
    }
    // Making the scope evaluates the values passed and the `.if` conditions,
    // for every instance, entered or not, so that `far_reads` is complete. A
    // scope that evaluates nothing is made only to be entered.
    if (x.params.empty() && def->body.blocks.empty()) {
        if (!follows(line, *def, nullptr)) return;
        ActiveBranches active;
        ParamScope child = instance_scope(scope(), *def, &line, active);
        instance(&line, *def, child, active);
    } else {
        ActiveBranches active;
        ParamScope child = instance_scope(scope(), *def, &line, active);
        if (follows(line, *def, &child)) instance(&line, *def, child, active);
    }
}

} // namespace spice
