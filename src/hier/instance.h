// How an X line makes an instance: the definition it binds to, whether a
// walk can follow it, and the parameters and active `.if` branches of the
// instance. The walk (walk.h) and the paths (path.h) share these rules.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include "models/selector.h"
#include "spice/eval.h"
#include "spice/levels.h"
#include "spice/netlist.h"
#include "text/chars.h"

namespace spice {

// How deep a hierarchy of subckt instances is followed
constexpr std::size_t kMaxHierarchyDepth = 256;

// Why an X line makes no instance
struct CallError {
    enum class Kind : std::uint8_t {
        NoSubckt,  // no definition of its subckt is visible
        NodeCount, // it has not as many nodes as the subckt has ports
        Recursive, // it is in an instance of the subckt that it calls
        TooDeep,   // it is below kMaxHierarchyDepth levels
    };
    Kind kind = Kind::NoSubckt;
    std::string name;      // of the subckt
    std::size_t nodes = 0; // NodeCount: of the line
    std::size_t ports = 0; // NodeCount: of the subckt
};

// The definition that an X line at the end of `path` calls by `name`: the
// nearest one up the path; a definition in an active branch is nearer than
// one of its level. Null when none is visible.
const SubcktDef* find_subckt(const InstancePath& path, std::string_view name);

// The same for the X line `line` at the end of `path`
inline const SubcktDef* binding(const InstancePath& path, const ElementLine& line) {
    return find_subckt(path, line.text(line.subckt_call().subckt));
}

// False with the error of an X line that makes no instance on any path: no
// definition (`def` null), or another node count.
bool fits_ports(const ElementLine& line, const SubcktDef* def, CallError& error);

// False with the error of an X line at the end of `path` that a walk cannot
// follow: no definition (`def` null), another node count, a definition that
// is open on the path, or too deep.
bool can_follow(const ElementLine& line, const SubcktDef* def, const InstancePath& path,
                CallError& error);

// Whether the key of a value on an element or X line is its multiplier, `m`.
// That of an X line multiplies the instance: the subckt does not see it.
inline bool is_multiplier(std::string_view key) {
    return key.size() == 1 && ascii_lower(key[0]) == 'm';
}
// The multiplier of an X line in `scope`, the one of the line: 1 without an `m=`, and of two
// the last one (deck `m_twice`).
EvalResult instance_multiplier(const ElementLine& line, const ParamScope& scope);

// The parameters of an instance and its active branches
struct LevelScope {
    ParamScope scope;
    ActiveBranches active;
};

// Those of the instance of `def` that `line` makes below the level `above`
// (null `line`: an instance with its defaults).
LevelScope instance_scope(const ParamScope& above, const SubcktDef& def, const ElementLine* line);
// The level of `netlist` with the parameters `top`, which must stay where it is
inline PathLevel level_of(const TopLevel& top, const Netlist& netlist) {
    return PathLevel{&top.scope, &netlist.top, &top.active.branches};
}
// The level of an instance of `def`; `made` must stay where it is.
inline PathLevel level_of(const LevelScope& made, const SubcktDef& def) {
    return PathLevel{&made.scope, &def.body, &made.active.branches, &def};
}

// The definitions that `def` is written inside, the outermost first.
std::vector<const SubcktDef*> text_parents(const SubcktDef& def);

// What the lines of a definition see as written, as a path: the top level
// `top` with its active branches, the definitions that `def` is written
// inside, then `def` (null: the top level alone). A definition has all its
// `.if` branches here: which are active depends on the instance. The levels
// have no parameters.
class WrittenPath {
  public:
    WrittenPath(const Level& top, const std::vector<const Level*>& active, const SubcktDef* def);
    InstancePath& levels() { return levels_; }

  private:
    InstancePath levels_;
    std::deque<std::vector<const Level*>> branches_; // of the definitions
};

} // namespace spice
