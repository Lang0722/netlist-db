// How an X line makes an instance: the definition it binds to, whether a
// walk can follow it, and the parameters and active `.if` branches of the
// instance. The walk (walk.h) and the paths (path.h) share these rules.
#pragma once

#include <string_view>
#include <vector>

#include "models/selector.h"
#include "spice/levels.h"
#include "spice/models.h"
#include "spice/netlist.h"
#include "text/chars.h"

namespace spice {

// The definition that an X line at the end of `path` calls by `name`: the
// nearest one up the path; a definition in an active branch is nearer than
// one of its level. Null when none is visible.
const SubcktDef* find_subckt(const InstancePath& path, std::string_view name);

// False with the error of an X line that makes no instance on any path: no
// definition (`def` null), or another node count.
bool fits_ports(const ElementLine& line, const SubcktDef* def, SelectError& error);

// False with the error of an X line at the end of `path` that a walk cannot
// follow: no definition (`def` null), another node count, a definition that
// is open on the path, or too deep.
bool can_follow(const ElementLine& line, const SubcktDef* def, const InstancePath& path,
                SelectError& error);

// Whether the key of a value on an element or X line is its multiplier, `m`.
// That of an X line multiplies the instance: the subckt does not see it.
inline bool is_multiplier(std::string_view key) {
    return key.size() == 1 && ascii_lower(key[0]) == 'm';
}

// The parameters of an instance and its active branches
struct LevelScope {
    ParamScope scope;
    ActiveBranches active;
};

// Those of the instance of `def` that `line` makes below the level `above`
// (null `line`: an instance with its defaults).
LevelScope instance_scope(const ParamScope& above, const SubcktDef& def, const ElementLine* line);
// The level of an instance of `def`; `made` must stay where it is.
inline PathLevel level_of(const LevelScope& made, const SubcktDef& def) {
    return PathLevel{&made.scope, &def.body, &made.active.branches, &def};
}

// The definitions that `def` is written inside, the outermost first.
std::vector<const SubcktDef*> text_parents(const SubcktDef& def);

} // namespace spice
