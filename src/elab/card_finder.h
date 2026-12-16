// The model card that a line other than a MOSFET names (a MOSFET has rules
// of its own: models/selector.h).
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>

#include "models/selector.h"
#include "spice/netlist.h"

namespace spice {

class CardFinder {
  public:
    // The card of the nearest level that has one named `name` (of any type),
    // seen from the end of `path`; `level` gets the index of that level.
    // Probed for an R line only (card kit `c_r_dynamic`).
    const Item<Model>* find(const InstancePath& path, std::string_view name, std::size_t& level);

  private:
    // By name in lower case; of a name defined twice, the last.
    using Cards = std::unordered_map<std::string, const Item<Model>*>;
    const Cards& cards_of(const Level& level);

    std::unordered_map<const Level*, Cards> by_level_;
};

} // namespace spice
