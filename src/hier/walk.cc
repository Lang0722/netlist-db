#include "hier/walk.h"

#include <algorithm>
#include <string>
#include <utility>

#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// The nearest one; a definition in an active branch is nearer than one of
// its level.
const SubcktDef* find_subckt(const InstancePath& path, string_view name) {
    std::string key = subckt_key(name);
    for (std::size_t k = path.size(); k-- > 0;) {
        const std::vector<const Level*>& branches = *path[k].branches;
        for (std::size_t b = branches.size(); b-- > 0;) {
            if (const SubcktDef* def = branches[b]->find_subckt_key(key)) return def;
        }
        if (const SubcktDef* def = path[k].level->find_subckt_key(key)) return def;
    }
    return nullptr;
}

// The `m` of the line multiplies the instance: the subckt does not see it.
ParamScope instance_scope(const ParamScope& scope, const SubcktDef& def, const SourceFile* file,
                          const std::vector<KeyValue>& passed, ActiveBranches& active) {
    ParamScope child = scope.child();
    // All the instances of `def` share its definitions.
    if (!child.use_shared(&def)) {
        for (const KeyValue& kv : def.def->params) {
            Origin origin{Origin::Kind::Default, def.file, kv.key, kv.value.text()};
            child.define(text_of(def.file->text, kv.key), value_ref(*def.file, kv.value), origin);
        }
        define_statements(child, def.body);
        child.keep_shared(&def);
    }
    auto is_multiplier = [&](const KeyValue& kv) {
        return equals_ignore_case(text_of(file->text, kv.key), "m");
    };
    for (const KeyValue& kv : passed) {
        if (is_multiplier(kv)) continue;
        Origin origin{Origin::Kind::Override, file, kv.key, kv.value.text()};
        child.pass(text_of(file->text, kv.key), value_ref(*file, kv.value), origin);
    }
    activate(child, def.body, active);
    // Computed now, so that a value passed down a deep hierarchy is not a
    // deep recursion later.
    for (const KeyValue& kv : passed) {
        if (!is_multiplier(kv)) (void)child.get(text_of(file->text, kv.key));
    }
    return child;
}

// False with the error of an X line that the walk cannot follow: no
// definition (`def` null), another node count, a subckt open above it, or
// too deep.
bool can_follow(const SubcktCall& x, const SubcktDef* def,
                const std::vector<const SubcktDef*>& expanding, SelectError& error) {
    if (def == nullptr) {
        error.kind = SelectError::Kind::NoSubckt;
    } else if (x.nodes.size() != def->def->ports.size()) {
        error.kind = SelectError::Kind::NodeCount;
        error.ports = def->def->ports.size();
        error.count = x.nodes.size();
    } else if (std::find(expanding.begin(), expanding.end(), def) != expanding.end()) {
        error.kind = SelectError::Kind::Recursive;
    } else if (expanding.size() >= kMaxHierarchyDepth) {
        error.kind = SelectError::Kind::TooDeep;
    } else {
        return true;
    }
    return false;
}

} // namespace

HierarchyWalk::HierarchyWalk(const Netlist& netlist)
    : netlist_(netlist), top_(top_level(netlist)), selector_(netlist.top, top_.active.branches) {}

HierarchyWalk::~HierarchyWalk() = default;

bool HierarchyWalk::follows(const ElementLine&, const SubcktDef&, const ParamScope*) {
    return true;
}

bool HierarchyWalk::run(string_view subckt) {
    PathLevel top{&top_.scope, &netlist_.top, &top_.active.branches};
    selector_.enter(top);
    path_.assign(1, top);
    if (subckt.empty()) {
        enter(nullptr, nullptr);
        level(top_.active);
        leave(nullptr);
        return true;
    }
    const SubcktDef* def = find_subckt(path_, subckt);
    if (def == nullptr) return false;
    ActiveBranches active;
    ParamScope child = instance_scope(top_.scope, *def, nullptr, {}, active);
    instance(nullptr, *def, child, active);
    return true;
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
        ParamScope child = instance_scope(scope(), *def, line.file, x.params, active);
        instance(&line, *def, child, active);
    } else {
        ActiveBranches active;
        ParamScope child = instance_scope(scope(), *def, line.file, x.params, active);
        if (follows(line, *def, &child)) instance(&line, *def, child, active);
    }
}

} // namespace spice
