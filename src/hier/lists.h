// Numbers for the lists of definitions that the lines of an instance see:
// two instances with one number see the same definitions.
#pragma once

#include <cstddef>
#include <map>
#include <utility>
#include <vector>

#include "spice/netlist.h"

namespace spice {

using ListNumber = std::size_t;
constexpr ListNumber kTopList = 0; // the top level with its active branches

// A level (a definition or an active branch) adds to the list when it has
// models, or (with `subckts`) subckts.
class Lists {
  public:
    explicit Lists(bool subckts = true) : subckts_(subckts) {}

    // `above` plus `level`; a level that adds nothing keeps `above`.
    ListNumber below(ListNumber above, const Level& level);
    ListNumber with_branches(ListNumber above, const Level& level,
                             const std::vector<const Level*>& branches);

  private:
    bool subckts_ = true;
    std::map<std::pair<ListNumber, const Level*>, ListNumber> numbers_;
};

} // namespace spice
