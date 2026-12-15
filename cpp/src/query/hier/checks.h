// The checks of the hierarchy that give diagnostics, and the counts of
// the lines on instance paths that make HSPICE reject the deck.
//
// A line on an instance path from the root gets an Error, and a line in a
// definition that no instance path reaches a Warning (HSPICE checks such
// lines only on instance paths). An analysis that stopped does not know
// the paths: an Error then.
#pragma once

#include <vector>

#include "query/hier/analyze.h"
#include "query/hier/rejections.h"
#include "query/hier/search.h"
#include "query/model.h"

namespace spice::query {

// Adds the diagnostics of the checks of `hier` (what the search `s` of
// `db` found) to `diags`, and sets `hier.dup_elements`. `infinite`: a
// call cycle makes the copies of a node infinite. Returns the counts for
// the note of the expanded totals.
Rejections check_hierarchy(const Database& db, Hier& hier, const Searched& s,
                           const LoadFacts& facts, bool infinite, std::vector<Diag>& diags);

} // namespace spice::query
