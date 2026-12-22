// The walk down the hierarchy: the levels it makes and the lines it reads.
#include "hier/walk.h"

#include <deque>
#include <utility>

namespace spice {

using std::string_view;

HierarchyWalk::HierarchyWalk(const Netlist& netlist)
    : netlist_(netlist), top_(top_level(netlist)), order_(netlist, top_.scope.parhier()),
      selector_(netlist.top, top_.active.branches) {
    if (order_.any()) top_.scope.set_creation_order(&order_);
}

HierarchyWalk::~HierarchyWalk() = default;

void HierarchyWalk::enter() {}
void HierarchyWalk::leave() {}
void HierarchyWalk::subckt_line(const ElementLine&, const SubcktDef*) {}

const SubcktDef* HierarchyWalk::top_subckt(string_view name) const {
    return find_subckt({PathLevel{&top_.scope, &netlist_.top, &top_.active.branches}}, name);
}

bool HierarchyWalk::run(string_view subckt) {
    const SubcktDef* root = subckt.empty() ? nullptr : top_subckt(subckt);
    if (root == nullptr && !subckt.empty()) return false;
    run(root);
    return true;
}

void HierarchyWalk::run(const SubcktDef* root) {
    PathLevel top{&top_.scope, &netlist_.top, &top_.active.branches};
    selector_.enter(top);
    path_.assign(1, top);
    prefix_.clear();
    stopped_ = false;
    if (root == nullptr) {
        enter();
        level(top_.active);
        leave();
        return;
    }
    // Its text parents, each an instance with its defaults, so that the lines
    // of `root` see their definitions and parameters
    std::deque<LevelScope> parents;
    for (const SubcktDef* parent : text_parents(*root)) {
        parents.push_back(instance_scope(scope(), *parent, nullptr));
        push(parents.back(), *parent);
    }
    follow(nullptr, *root);
    path_.resize(1);
}

void HierarchyWalk::push(const LevelScope& made, const SubcktDef& def) {
    path_.push_back(level_of(made, def));
    selector_.enter(path_.back());
}

void HierarchyWalk::follow(const ElementLine* line, const SubcktDef& def) {
    read(line, def, instance_scope(scope(), def, line));
}

void HierarchyWalk::read(const ElementLine* line, const SubcktDef& def, const LevelScope& made) {
    const std::size_t above = prefix_.size();
    if (line != nullptr) prefix_.append(line->name()).push_back('.');
    push(made, def);
    enter();
    level(made.active);
    leave();
    path_.pop_back();
    prefix_.resize(above);
}

void HierarchyWalk::level(const ActiveBranches& active) {
    const Level& level = *path_.back().level;
    for (const ConditionError& e : active.errors) {
        SelectError error;
        error.kind = SelectError::Kind::Condition;
        error.name.assign(e.condition);
        error.error = e.error;
        problem(nullptr, std::move(error));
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
    const SubcktDef* def = find_subckt(path_, line.text(line.subckt_call().subckt));
    subckt_line(line, def);
    if (stopped_) return;
    SelectError error;
    if (can_follow(line, def, path_, error)) {
        follow(&line, *def);
    } else {
        problem(&line, std::move(error));
    }
}

} // namespace spice
