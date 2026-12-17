// The analysis of the hierarchy, run once by the load: the X line bindings,
// the copies of each definition, the expanded totals and the diagnostics.
#pragma once

#include <cstddef>
#include <vector>

#include "query/old/hier/search.h"
#include "query/old/model.h"

namespace spice::query::old {

// What the load found, reported with the totals
struct LoadFacts {
    // Error diagnostics: a statement that an error skipped can define a name
    std::size_t errors = 0;
    // `.prot` regions are not read: a name can be defined there
    std::size_t protected_regions = 0;
};

// Diagnostics in this order: call cycles, X lines with no visible
// definition, port counts, `m` <= 0, element names given twice, and an
// analysis that stopped. `budget`: see `search`.
void analyze(const Database& db, const LoadFacts& facts, Hier& hier, std::vector<Diag>& diags,
             std::size_t budget = kDefaultBudget);

} // namespace spice::query::old
