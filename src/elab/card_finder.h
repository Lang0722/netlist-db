// The model card that a line other than a MOSFET names (a MOSFET has rules
// of its own: models/selector.h), and what an X line calls when it is no subckt.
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

// The model that a line names, when it has no card that the line can use
struct MissingCard {
    std::string_view model; // as the line writes it; empty: the line has its card, or no model
    // The nearest card of that name, whose type the line cannot use; null: none
    const Item<Model>* card = nullptr;
};

// What `missing` (its `model` is not empty) is on a line of `kind`, for a message
std::string missing_card_message(RecordKind kind, const MissingCard& missing);

// Whether HSPICE rejects the `l` card `card` on an L line: its last `level` is
// not 3 (golden `ind_model_nolevel`, `ind_level_twice`). A level that is an
// expression is not checked.
bool inductor_level_wrong(const Item<Model>& card);

// What can be the name that an X line calls, when no definition of such a subckt
// is visible from the line
struct Callee {
    enum class Kind : std::uint8_t {
        None,      // nothing: HSPICE rejects the deck (golden `hier_top_nested_only`)
        ModelType, // a Verilog-A module: `card` has a type that HSPICE does not have
        Hdl,       // a Verilog-A module: the netlist has an `.hdl` line
        Protected, // a subckt of a `.prot` region (golden `prot_subckt`)
    };
    Kind kind = Kind::None;
    // The card of the name, of any type, and the index of its level in the path;
    // null when none is visible. It decides: a card of a type that HSPICE has is
    // no module, also with an `.hdl` line (golden `hier_model_callee`).
    const Item<Model>* card = nullptr;
    std::size_t level = 0;
};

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

    // What the X line `line` of `netlist` at the end of `path` calls. No
    // definition of such a subckt is visible from it.
    Callee callee(const Netlist& netlist, const InstancePath& path, const ElementLine& line);

  private:
    // By name in lower case; of a name defined twice, the last.
    using Cards = std::unordered_map<std::string, const Item<Model>*>;
    const Cards& cards_of(const Level& level);

    std::unordered_map<const Level*, Cards> by_level_;
};

} // namespace spice
