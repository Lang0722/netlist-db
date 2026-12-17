// Tables computed before the search of the hierarchy, each in one pass. "By
// name" means over every definition a name can bind to: one of them is bound
// on each path, so the result holds for every path.
#pragma once

#include <cstdint>
#include <vector>

#include "query/old/model.h"
#include "query/old/rows.h"

namespace spice::query::old {

struct DefTable {
    // By definition: in the first run, and neither a second definition of
    // a name nor inside one
    std::vector<bool> active;
    // By definition (active or not): its non-X element lines of the first run
    std::vector<std::uint32_t> devices;
    // By active definition: indexes of its X lines of the first run
    Rows x_lines;
    // By name: an X line of `x_lines` calls it
    std::vector<bool> called;

    explicit DefTable(const Database& db);
};

struct NamedDef {
    Sym name;
    DefId def;
};

class DefsByName {
  public:
    DefsByName() = default;
    // Stable: the definitions of one name keep their order in `defs`
    explicit DefsByName(std::vector<NamedDef> defs);

    View<NamedDef> of(Sym name) const;
    bool has(Sym name) const { return !of(name).empty(); }
    const std::vector<NamedDef>& all() const { return defs_; }

  private:
    std::vector<NamedDef> defs_; // sorted by name
};

// By definition: an instance path can reach it (by name, so it can be a
// false yes), or the `top` of the load is written inside it.
std::vector<bool> reach_by_name(const Database& db, const DefTable& defs);

// By definition: it or a definition below it (by name) has an X line that
// calls a name of `nested_in`. Below a definition that is not hot, every X
// line binds at the top level on every path.
std::vector<bool> hot_defs(const Database& db, const Rows& x_lines, const DefsByName& nested_in);

} // namespace spice::query::old
