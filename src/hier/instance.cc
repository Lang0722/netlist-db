// How an X line makes an instance.
#include "hier/instance.h"

#include <algorithm>
#include <string>

#include "netlist/level_walk.h"
#include "text/chars.h"

namespace spice {

const SubcktDef* find_subckt(const InstancePath& path, std::string_view name) {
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

bool fits_ports(const ElementLine& line, const SubcktDef* def, SelectError& error) {
    const SubcktCall& x = line.subckt_call();
    if (def == nullptr) {
        error.kind = SelectError::Kind::NoSubckt;
        error.name.assign(line.text(x.subckt));
        return false;
    }
    if (x.nodes.size() == def->def->ports.size()) return true;
    error.kind = SelectError::Kind::NodeCount;
    error.name.assign(def->name());
    error.ports = def->def->ports.size();
    error.count = x.nodes.size();
    return false;
}

bool can_follow(const ElementLine& line, const SubcktDef* def, const InstancePath& path,
                SelectError& error) {
    if (!fits_ports(line, def, error)) return false;
    auto fail = [&](SelectError::Kind kind) {
        error.kind = kind;
        error.name.assign(def->name());
        return false;
    };
    std::size_t instances = 0;
    for (const PathLevel& level : path) {
        if (level.def == def) return fail(SelectError::Kind::Recursive);
        if (level.def != nullptr) ++instances;
    }
    return instances < kMaxHierarchyDepth || fail(SelectError::Kind::TooDeep);
}

// The `m` of the line multiplies the instance: the subckt does not see it.
LevelScope instance_scope(const ParamScope& above, const SubcktDef& def, const ElementLine* line) {
    LevelScope made{above.child(line, &def), {}};
    ParamScope& child = made.scope;
    // All the instances of `def` share its definitions.
    if (!child.use_shared(&def)) {
        for (const KeyValue& kv : def.def->params) {
            Origin origin{Origin::Kind::Default, def.file, kv.key, kv.value.text()};
            child.define(text_of(def.file->text, kv.key), value_ref(*def.file, kv.value), origin);
        }
        define_statements(child, def.body);
        child.keep_shared(&def);
    }
    if (line == nullptr) {
        activate(child, def.body, made.active);
        return made;
    }
    const std::vector<KeyValue>& passed = line->subckt_call().params;
    for (const KeyValue& kv : passed) {
        if (is_multiplier(line->text(kv.key))) continue;
        Origin origin{Origin::Kind::Override, line->file, kv.key, kv.value.text()};
        child.pass(line->text(kv.key), value_ref(*line->file, kv.value), origin);
    }
    activate(child, def.body, made.active);
    // Computed now, so that a value passed down a deep hierarchy is not a
    // deep recursion later.
    for (const KeyValue& kv : passed) {
        const std::string_view key = line->text(kv.key);
        if (!is_multiplier(key)) (void)child.get(key);
    }
    return made;
}

EvalResult instance_multiplier(const ElementLine& line, const ParamScope& scope) {
    const KeyValue* last = nullptr;
    for (const KeyValue& kv : line.subckt_call().params) {
        if (is_multiplier(line.text(kv.key))) last = &kv;
    }
    return last == nullptr ? EvalResult::of(1) : scope.eval(value_ref(*line.file, last->value));
}

std::vector<const SubcktDef*> text_parents(const SubcktDef& def) {
    std::vector<const SubcktDef*> parents;
    for (const SubcktDef* p = def.parent; p != nullptr; p = p->parent) parents.push_back(p);
    std::reverse(parents.begin(), parents.end());
    return parents;
}

WrittenPath::WrittenPath(const Level& top, const std::vector<const Level*>& active,
                         const SubcktDef* def)
    : levels_{PathLevel{nullptr, &top, &active}} {
    if (def == nullptr) return;
    std::vector<const SubcktDef*> defs = text_parents(*def);
    defs.push_back(def);
    for (const SubcktDef* at : defs) {
        std::vector<const Level*>& branches = branches_.emplace_back();
        for_each_branch(at->body, [&](const Level& level) {
            if (&level != &at->body) branches.push_back(&level);
        });
        levels_.push_back(PathLevel{nullptr, &at->body, &branches, at});
    }
}

} // namespace spice
