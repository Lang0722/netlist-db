// Which definition a name names (the rule of `LoadOptions::top` and of
// the queries that take the name of a subckt), and whether a definition is
// active.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "query/model.h"

namespace spice::query {

// Whether `id` and every definition that it is written inside are active:
// in the first run, and not a second definition of a name.
bool def_active(const Database& db, DefId id);

// What `find_def` found
struct DefLookup {
    enum class Kind { Found, NotFound, Ambiguous };
    Kind kind = Kind::NotFound;
    DefId def = kNoDef; // Found
    // Ambiguous: the qualified names of the active nested definitions with
    // the name, each once, in the order of the deck
    std::vector<std::string> names;
};

// The definition that `name` names, in any letter case: `a>b` is the
// nested `b` of the active top level `a`; a plain name is the active
// definition of the top level, else the one active nested definition with
// that name. A name of a definition can hold `>` (`bus<1>`), so the name
// as written is looked for first.
DefLookup find_def(const Database& db, std::string_view name);

} // namespace spice::query
