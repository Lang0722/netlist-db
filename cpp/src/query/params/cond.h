// The truth of the `.if` conditions of the branches that hold `.connect`
// statements.
//
// The queries read every branch of an `.if` block (diagnostic `if_block`),
// but HSPICE applies a `.connect` statement of a branch that it does not
// take nowhere (decks `connect_if_false`, `connect2_if_false_used` of
// `scripts/hspice_kit/connect`). So the conditions of those branches are
// evaluated, with the resolver of this directory, as a text of the top
// level. A condition is true when its value is not 0, as the model
// selector reads it.
//
// A condition in a subckt can depend on the instance: each instance
// evaluates it with its own parameters. The answers read the nets of a
// definition, not of an instance, so such a condition is evaluated only
// when it names no parameter. A condition that names one, or that has no
// value, leaves its branch unknown, and the answers apply its statements
// with a caveat.
#pragma once

#include <vector>

#include "query/model.h"

namespace spice::query {

// Whether HSPICE takes each branch of `db.if_branches`. The load keeps
// the answer in `Database::if_taken`.
std::vector<Taken> branches_taken(const Database& db);

} // namespace spice::query
