// Which definition a subckt name names (for `LoadOptions::top` and the
// queries), and whether a definition is active.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "query/old/model.h"

namespace spice::query::old {

// `id` and every definition it is written inside are in the first run and
// not a second definition of a name.
bool def_active(const Database& db, DefId id);

struct DefLookup {
    enum class Kind { Found, NotFound, Ambiguous };
    Kind kind = Kind::NotFound;
    DefId def = kNoDef; // Found
    // Ambiguous: the qualified names of the candidates, in deck order
    std::vector<std::string> names;
};

// In any letter case: `a>b` is the nested `b` of the active top-level `a`; a
// plain name is the active top-level definition, else the one active nested
// definition of that name. A name can hold `>` (`bus<1>`), so the name as
// written is looked for first.
DefLookup find_def(const Database& db, std::string_view name);

} // namespace spice::query::old
