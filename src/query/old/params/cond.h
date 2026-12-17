// The truth of the `.if` conditions of the branches that hold `.connect`
// statements: HSPICE joins nothing for a branch that it does not take (decks
// `connect_if_false`, `connect2_if_false_used`). A condition is evaluated as
// a top-level text and is true when not 0. The nets are of a definition, not
// an instance, so a condition that names a parameter, or has no value,
// leaves its branch unknown (its statements apply, with a caveat).
#pragma once

#include <vector>

#include "query/old/model.h"

namespace spice::query::old {

// For each branch of `db.if_branches`; the load keeps it in `db.if_taken`.
std::vector<Taken> branches_taken(const Database& db);

} // namespace spice::query::old
