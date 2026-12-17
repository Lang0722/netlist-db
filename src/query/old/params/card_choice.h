// Which `.model` card an element uses on its instance path: the nearest one
// from the level of the element up, as models/selector.h does (decks
// `q_model_dynamic`, `q_localhide`). Bin ranges are evaluated at the level
// that defines the bin; L and W with the line's parameters, times `.option
// scale`. Known gap (`scripts/hspice_kit/README.md`): HSPICE evaluates the
// ranges in the first MOSFET (breadth-first) that looks at the bin; a
// caveat says when that can change a choice.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "query/answers.h"
#include "query/old/model.h"
#include "query/old/params/resolver.h"

namespace spice::query::old {

struct CardChoice {
    const ModelDef* card = nullptr; // null: `why` says why
    std::size_t level = 0;          // whose definition holds the card
    std::string why;
    bool has_selection = false; // a MOSFET: its size and bin
    BinChoice selection;
    std::vector<std::string> caveats;
};

// For a line that is not a MOSFET: the nearest card of the name in the first
// run, from `level` up.
CardChoice choose_card(const Resolver& resolver, std::size_t level, DefId holder,
                       const Element& e, Sym model);

// At each level from `level` up: an NMOS or PMOS card of the name, else the
// first bin `model.N` (deck order) whose ranges hold the MOSFET. A bin with
// no limits, or a range with no value, stops the search, as it stops HSPICE.
CardChoice choose_bin(Resolver& resolver, std::size_t level, ElemAt at, Sym model);

struct BoundBelow {
    std::string name;
    std::string scope; // of the level that binds it for the level below
};

// The names that the text of `p`, evaluated at `at`, reads and that the
// level `below` would resolve otherwise.
std::vector<BoundBelow> bound_below(Resolver& resolver, const ParamDef& p, std::size_t at,
                                    std::size_t below);

} // namespace spice::query::old
