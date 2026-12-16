// The query `resolve_model`: the `.model` card of an element and the
// values of its parameters.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/model.h"

namespace spice::query {

// The `.model` card that the element at `path` (a MOSFET, an R, C or L
// line with a model, a diode, a BJT) uses on its instance path, and its
// `key=value` items, each as written and evaluated where the card is
// defined, with its chain (the first step is the item of the card,
// `StepKind::ModelParam`). `names` (any letter case) picks the items of
// those names, in that order, and a name that the card does not set gives
// an item with no value; with no names, all the items, in the order of the
// card. The items come in pages.
//
// The card is the nearest one on the instance path, from the level of the
// element up (card_choice.h); `selection` gives the size of a MOSFET and
// the ranges of its bin. With no card, the answer has `unresolved` and no
// items.
//
// Each item is evaluated where the card is defined: a card of the top
// level with the parameters of the top level, a card inside a subckt with
// the parameters of the instance of that subckt on the path. HSPICE was
// measured to do so for the ranges of a bin (decks `q_limits_mac_*`,
// `q_limits_nested_*`) and for the other parameters of a card (the card
// kit, `scripts/hspice_kit/cards`). The values are those written on the
// card: the simulator derives the values that a device uses from them
// (the bin terms with Leff and Weff, the temperature), and those are not
// computed.
//
// False with an error when the path names no element, or an element with
// no model (an X line, a source, an R line with no model word).
bool resolve_model(const Database& db, std::string_view path,
                   const std::vector<std::string>& names, const Page& page, ModelParams& answer,
                   QueryError& error);

} // namespace spice::query
