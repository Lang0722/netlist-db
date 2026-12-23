// The subckts that an instance path can re-enter: those on a cycle of
// calls, and those whose lines lead to one. Only under these subckts do the
// counts of an instance depend on the path above it.
#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "spice/netlist.h"

namespace spice {

// Answers for the definitions that are asked for, and reads no others. A call
// goes by name, so a definition counts as every definition of its name.
class Reentrant {
  public:
    // `netlist` must outlive it.
    explicit Reentrant(const Netlist& netlist);

    bool holds(const SubcktDef& def);

  private:
    std::vector<std::string> callees_of(const std::string& name) const;

    const Netlist& netlist_;
    // By name, those that are not in `netlist_.top.subckts`: in an `.if`
    // branch of the top level, or inside another definition
    std::unordered_map<std::string, std::vector<const SubcktDef*>> inside_;
    std::unordered_map<std::string, bool> known_; // by name
};

} // namespace spice
