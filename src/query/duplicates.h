// Element lines of one level that share a name. HSPICE rejects a deck where
// one instance path reads two lines of one name, in any letter case (golden
// `elem_dup_name`, `hier_dup_instance`), and checks no level that no path
// reaches (`elem_dup_name_unused`). A path lookup takes the first line.
#pragma once

#include <string_view>
#include <vector>

#include "spice/netlist.h"

namespace spice::query {

struct DuplicateName {
    const ElementLine* line = nullptr;  // a later line of the name
    const ElementLine* first = nullptr; // the first line of the name
    // One of the two lines is in an `.if` branch, so an instance may read
    // only one of them
    bool in_branch = false;
};

// The lines of `level` as written whose name an earlier line has, in netlist
// order. Two lines in two branches of one block are never read together, so
// they are not duplicates.
std::vector<DuplicateName> duplicate_names(const Level& level);

// Whether more than one line of `level` as written, its `.if` branches
// included, has the name `name` (any letter case): a quick test before
// `duplicate_names`.
bool named_twice(const Level& level, std::string_view name);

} // namespace spice::query
