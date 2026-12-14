// The model card that a line names, for the lines other than MOSFETs (a
// MOSFET has rules of its own: see models/selector.h).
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
    // The card named `name`, seen from the end of `path`: the one of the
    // nearest level that has a card of that name (of any type). `level`
    // gets the place of that level in the path. Null when no level has
    // one.
    //
    // (This rule is the usual one of a name in a hierarchy. It was not
    // measured on HSPICE, as the rules of the MOSFET models were.)
    const Item<Model>* find(const InstancePath& path, std::string_view name, std::size_t& level);

  private:
    // The cards of a level by name in lower case (the last one of a name)
    using Cards = std::unordered_map<std::string, const Item<Model>*>;
    const Cards& cards_of(const Level& level);

    std::unordered_map<const Level*, Cards> by_level_;
};

} // namespace spice
