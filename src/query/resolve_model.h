// The answer `resolve_model`: the `.model` card that an element uses on its
// instance path, as the engine chooses it, and the values of its items.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// The caveats of each answer with a card: where its parameters are evaluated, and that they are
// not what the simulator makes of them
std::vector<std::string> usual_card_caveats();

// The card of the element `path` (`x1.m3`, any case): for a MOSFET the
// selector's choice (models/selector.h), for an R, C, L, D or Q line the
// nearest card of its type (elab/card_finder.h). Its `key=value` items are
// as written (no bin terms, no temperature), each evaluated in the scope
// where the card is defined (decks `bin_limits_of_instance`, `bin_limits_outer_card`,
// `card_*`). `names` picks items in that order (a name
// the card does not set gives an item with no value); none: all, in card
// order. With no card, `unresolved` and no items. False with an error when
// the path names no element, or one with no model.
bool resolve_model(const Session& session, std::string_view path,
                   const std::vector<std::string>& names, const Page& page, ModelParams& answer,
                   QueryError& error);

} // namespace spice::query
