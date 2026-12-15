// What the search of the hierarchy reads, computed before it starts: the
// table of each definition (active, devices, X lines), and, by name, the
// definitions that an instance path can reach and the ones whose lookups
// depend on the path. Each is one pass over the definitions and the X
// lines.
//
// "By name" means over every definition that a name can bind to: a name
// binds to one of them on each path, so the result holds for every path.
#pragma once

#include <cstdint>
#include <vector>

#include "query/model.h"
#include "query/rows.h"

namespace spice::query {

// What the analysis reads of each definition
struct DefTable {
    // By definition: in the first run, and neither a second definition of
    // a name nor inside one
    std::vector<bool> active;
    // By definition of the first run (also one that is not active): its
    // element lines of the first run that are not X lines
    std::vector<std::uint32_t> devices;
    // By definition: the X lines of the first run (indexes of its
    // elements) when it is active
    Rows x_lines;
    // By name: an X line of `x_lines` calls it
    std::vector<bool> called;

    explicit DefTable(const Database& db);
};

// A definition under a name
struct NamedDef {
    Sym name;
    DefId def;
};

// Definitions by name
class DefsByName {
  public:
    DefsByName() = default;
    // The definitions of one name keep the order that they have in `defs`
    explicit DefsByName(std::vector<NamedDef> defs);

    // The definitions of `name`
    View<NamedDef> of(Sym name) const;
    bool has(Sym name) const { return !of(name).empty(); }
    // Every definition, by name
    const std::vector<NamedDef>& all() const { return defs_; }

  private:
    std::vector<NamedDef> defs_; // sorted by name
};

// By definition: an instance path from the root can reach it (by name, so
// this can say yes for a definition that no path reaches), or the `top`
// of the load is written inside it.
std::vector<bool> reach_by_name(const Database& db, const DefTable& defs);

// By definition: an X line in it, or in a definition that one of its X
// lines can bind to (by name), and so on down, calls a name of
// `nested_in`. An X line below a definition that is not "hot" binds at
// the top level on every path.
std::vector<bool> hot_defs(const Database& db, const Rows& x_lines, const DefsByName& nested_in);

} // namespace spice::query
