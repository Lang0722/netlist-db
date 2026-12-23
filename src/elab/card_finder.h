// The model card that a line other than a MOSFET names (a MOSFET has rules
// of its own: models/selector.h).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

#include "models/selector.h"
#include "spice/netlist.h"

namespace spice {

// The card that an R, C, L, D or Q line uses, or why it has none.
struct LineCard {
    enum class Status : std::uint8_t {
        Found,
        NoCard,    // no card of the name on the instance path
        WrongType, // the nearest card of the name is of a type the line cannot use
    };
    Status status = Status::NoCard;
    // Found, WrongType: the card of the nearest level that has one of the name
    const Item<Model>* card = nullptr;
    std::size_t level = 0; // the index of that level in the path
};

// Whether HSPICE rejects the `l` card `card` on an L line: its last `level` is
// not 3 (golden `ind_model_nolevel`, `ind_level_twice`). A level that is an
// expression is not checked.
bool inductor_level_wrong(const Item<Model>& card);

class CardFinder {
  public:
    // The card of the nearest level that has one named `name` (of any type),
    // seen from the end of `path`; `level` gets the index of that level.
    // Probed for an R line only (card kit `c_r_dynamic`).
    const Item<Model>* find(const InstancePath& path, std::string_view name, std::size_t& level);

    // The card `name` of a line of `kind` (R, C, L, D or Q) at the end of
    // `path`: the nearest card of the name, of the type of the line (`r`,
    // `c`, `l`, `d`; `npn` or `pnp` for Q).
    LineCard line_card(const InstancePath& path, RecordKind kind, std::string_view name);

  private:
    // By name in lower case; of a name defined twice, the last.
    using Cards = std::unordered_map<std::string, const Item<Model>*>;
    const Cards& cards_of(const Level& level);

    std::unordered_map<const Level*, Cards> by_level_;
};

} // namespace spice
