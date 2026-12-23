// The lines of one instance, a level at the end of an InstancePath, and the
// nodes that they name. The rule for what net a name is: netlist/level_nets.h.
#pragma once

#include <string_view>
#include <vector>

#include "models/selector.h"
#include "netlist/level_nets.h"
#include "spice/levels.h"
#include "spice/netlist.h"

namespace spice {

// The lines of `level` and of its active branches, in netlist order
std::vector<const ElementLine*> elements_of(const PathLevel& level);
std::vector<const Item<Connect>*> connects_of(const PathLevel& level);

// Two lines of one name, in any letter case. HSPICE rejects the deck where an instance reads
// both (golden `elem_dup_name`, `hier_dup_instance`, `elem_dup_name_unused`).
struct SameName {
    const ElementLine* line = nullptr;
    const ElementLine* first = nullptr; // the first one of the name: a path takes it
};
// For each of `lines`, those of an instance, whose name an earlier one has
std::vector<SameName> same_names(const std::vector<const ElementLine*>& lines);

// Appends the nodes of `line` as written, in pin order, as the instance at
// the end of `path` reads them (its models entered): `line_nodes`, but for a
// MOSFET all the words before its model name
void instance_nodes(const ElementLine& line, const InstancePath& path, const Selector& selector,
                    std::vector<std::string_view>& out);

// The joins of `statements`, the `connects_of` the instance at the end of
// `path`. `more_used`: nodes that lines other than its element lines name
// (the records of a DSPF).
ConnectJoins instance_joins(const std::vector<const Item<Connect>*>& statements,
                            const InstancePath& path, const Selector& selector,
                            const std::vector<std::string_view>& more_used = {});

// The `.global` nets of the netlist whose top level is `top`, its models
// entered
GlobalNets global_nets(const PathLevel& top, const Selector& selector);

} // namespace spice
