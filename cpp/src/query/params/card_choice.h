// Which `.model` card an element uses on its instance path.
//
// The card is looked up along the instance path of the element, from the
// level of the element up to the top level, as the model selector looks
// up the card of a MOSFET (models/selector.h; decks `q_model_dynamic`,
// `q_localhide` of `scripts/hspice_kit`): at each level, a card with the
// model name of the line, else, for a MOSFET, the first bin `name.N` (in
// the order of the deck) whose ranges hold the MOSFET. The ranges of a bin
// are evaluated at the level that defines the bin, and L and W with the
// parameters of the line, times `.option scale`.
//
// The ranges have one known gap (`scripts/hspice_kit/README.md`): the
// first MOSFET that looks at a bin (breadth-first) evaluates them in its
// own instance. A caveat says when that can change a choice.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "query/answers.h"
#include "query/model.h"
#include "query/params/resolver.h"

namespace spice::query {

// The card of an element, or why it has none
struct CardChoice {
    // The card, and the level of the path whose definition holds it. Null
    // when there is none: `why` says why.
    const ModelDef* card = nullptr;
    std::size_t level = 0;
    std::string why;
    // For a MOSFET: its size and its bin
    bool has_selection = false;
    BinChoice selection;
    std::vector<std::string> caveats; // on the choice
};

// The card `model` of the line `e` (not a MOSFET) of the definition
// `holder`, at the level `level` of the path of `resolver`: the nearest
// level, from the one of the line up, whose definition holds a card of
// that name in the first run.
CardChoice choose_card(const Resolver& resolver, std::size_t level, DefId holder,
                       const Element& e, Sym model);

// The card of the MOSFET `at`, whose model name is `model`, at the level
// `level` of the path of `resolver`: at each level of the path, from the
// one of the MOSFET up, an NMOS or PMOS card of that name, else the first
// bin `model.N` whose ranges, evaluated at that level, hold the MOSFET. A
// bin of the name without its limits, or a range with no value, stops the
// search, as it stops HSPICE.
CardChoice choose_bin(Resolver& resolver, std::size_t level, ElemAt at, Sym model);

// A name that a text reads, and the scope of the level that binds it for
// a level below the text
struct BoundBelow {
    std::string name;
    std::string scope;
};

// The names that the text of `p`, evaluated at the level `at`, reads and
// that the level `below` (under `at`) sees otherwise: another definition,
// or one where the level `at` has none.
std::vector<BoundBelow> bound_below(Resolver& resolver, const ParamDef& p, std::size_t at,
                                    std::size_t below);

} // namespace spice::query
