// The checks of the hierarchy that give diagnostics, and the counts of the
// lines on instance paths that make HSPICE reject the deck. A line on an
// instance path gets an Error; elsewhere a Warning, as HSPICE checks only
// instance paths (golden `hier_unused_cycle_unres`). An analysis that stopped
// does not know the paths: an Error then.
#pragma once

#include <vector>

#include "query/old/hier/analyze.h"
#include "query/old/hier/rejections.h"
#include "query/old/hier/search.h"
#include "query/old/model.h"

namespace spice::query::old {

// Adds the diagnostics to `diags` and sets `hier.dup_elements`. `infinite`:
// a call cycle makes the copies of a node infinite. Returns the counts for
// the note of the expanded totals.
Rejections check_hierarchy(const Database& db, Hier& hier, const Searched& s,
                           const LoadFacts& facts, bool infinite, std::vector<Diag>& diags);

} // namespace spice::query::old
