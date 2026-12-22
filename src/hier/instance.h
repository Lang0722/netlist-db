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
bool fits_ports(const SubcktCall& x, const SubcktDef* def, SelectError& error);

// False with the error of an X line that a walk cannot follow: one that does
// not fit the ports, a definition open above it (`expanding`, the definitions
// of the instances on the path), or too deep.
bool can_follow(const SubcktCall& x, const SubcktDef* def,
                const std::vector<const SubcktDef*>& expanding, SelectError& error);

// Whether the key of a value on an element or X line is its multiplier, `m`.
// That of an X line multiplies the instance: the subckt does not see it.
inline bool is_multiplier(std::string_view key) {
    return key.size() == 1 && ascii_lower(key[0]) == 'm';
}

// The parameters of the instance of `def` that `line` makes below the level
// `above` (null `line`: an instance with its defaults), and its active
// branches.
ParamScope instance_scope(const ParamScope& above, const SubcktDef& def, const ElementLine* line,
                          ActiveBranches& active);

// The definitions that `def` is written inside, the outermost first.
std::vector<const SubcktDef*> text_parents(const SubcktDef& def);

} // namespace spice
