// The query `resolve_model`: the `.model` card of an element and the
// values of its parameters.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/old/model.h"

namespace spice::query::old {

// The `.model` card that the element at `path` uses (card_choice.h) and its
// `key=value` items, as written on the card (no bin terms, no temperature),
// each evaluated in the scope where the card is defined (decks
// `q_limits_mac_*`, `q_limits_nested_*`, `scripts/hspice_kit/cards`).
// `names` picks items in that order (an unset name gives an item with no
// value); none: all, in card order. With no card, `unresolved` and no items.
// False with an error when the path names no element or one with no model.
bool resolve_model(const Database& db, std::string_view path,
                   const std::vector<std::string>& names, const Page& page, ModelParams& answer,
                   QueryError& error);

} // namespace spice::query::old
