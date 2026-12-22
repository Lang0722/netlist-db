// How an X line makes an instance.
#include "hier/instance.h"

#include <algorithm>
#include <string>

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

bool fits_ports(const SubcktCall& x, const SubcktDef* def, SelectError& error) {
    if (def == nullptr) {
        error.kind = SelectError::Kind::NoSubckt;
        return false;
    }
    if (x.nodes.size() == def->def->ports.size()) return true;
    error.kind = SelectError::Kind::NodeCount;
    error.ports = def->def->ports.size();
    error.count = x.nodes.size();
    return false;
}

bool can_follow(const SubcktCall& x, const SubcktDef* def,
                const std::vector<const SubcktDef*>& expanding, SelectError& error) {
    if (!fits_ports(x, def, error)) return false;
    if (std::find(expanding.begin(), expanding.end(), def) != expanding.end()) {
        error.kind = SelectError::Kind::Recursive;
    } else if (expanding.size() >= kMaxHierarchyDepth) {
        error.kind = SelectError::Kind::TooDeep;
    } else {
        return true;
    }
    return false;
}

// The `m` of the line multiplies the instance: the subckt does not see it.
ParamScope instance_scope(const ParamScope& above, const SubcktDef& def, const ElementLine* line,
                          ActiveBranches& active) {
    ParamScope child = above.child(line, &def);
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
        activate(child, def.body, active);
        return child;
    }
    const std::vector<KeyValue>& passed = line->subckt_call().params;
    auto is_multiplier = [&](const KeyValue& kv) {
        return equals_ignore_case(line->text(kv.key), "m");
    };
    for (const KeyValue& kv : passed) {
        if (is_multiplier(kv)) continue;
        Origin origin{Origin::Kind::Override, line->file, kv.key, kv.value.text()};
        child.pass(line->text(kv.key), value_ref(*line->file, kv.value), origin);
    }
    activate(child, def.body, active);
    // Computed now, so that a value passed down a deep hierarchy is not a
    // deep recursion later.
    for (const KeyValue& kv : passed) {
        if (!is_multiplier(kv)) (void)child.get(line->text(kv.key));
    }
    return child;
}

std::vector<const SubcktDef*> text_parents(const SubcktDef& def) {
    std::vector<const SubcktDef*> parents;
    for (const SubcktDef* p = def.parent; p != nullptr; p = p->parent) parents.push_back(p);
    std::reverse(parents.begin(), parents.end());
    return parents;
}

} // namespace spice
