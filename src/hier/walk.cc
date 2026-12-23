// The walk down the hierarchy: the levels it makes and the lines it reads.
#include "hier/walk.h"

#include <deque>
#include <utility>

#include "models/instance_nodes.h"

namespace spice {

using std::string_view;

HierarchyWalk::HierarchyWalk(const Netlist& netlist, const SweepPoint& point)
    : netlist_(netlist), top_(top_level(netlist, point)), order_(netlist, top_.scope.parhier()),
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

// The frames of `level`, `read_line`, `follow` and `read` are on the stack once
// for each level of the hierarchy, so what is seldom needed is in functions of
// its own (tests/stack_test.cc).
void HierarchyWalk::level(const ActiveBranches& active) {
    for (const ConditionError& error : active.errors) condition_problem(error);
    for (const ElementLine* line : elements_of(path_.back())) read_line(*line);
}

void HierarchyWalk::read_line(const ElementLine& line) {
    if (stopped_) return;
    if (line.kind() != RecordKind::SubcktCall) {
        element(line);
    } else if (const SubcktDef* def = followed(line)) {
        follow(&line, *def);
    }
}

// The definition that the walk follows the X line `line` into. Null when it
// cannot, which `problem` is told, or when the walk stopped.
const SubcktDef* HierarchyWalk::followed(const ElementLine& line) {
    const SubcktDef* def = find_subckt(path_, line.text(line.subckt_call().subckt));
    subckt_line(line, def);
    if (stopped_) return nullptr;
    SelectError error;
    if (can_follow(line, def, path_, error)) return def;
    problem(&line, std::move(error));
    return nullptr;
}

void HierarchyWalk::condition_problem(const ConditionError& failed) {
    SelectError error;
    error.kind = SelectError::Kind::Condition;
    error.name.assign(failed.condition);
    error.error = failed.error;
    error.block = failed.block;
    problem(nullptr, std::move(error));
}

} // namespace spice
