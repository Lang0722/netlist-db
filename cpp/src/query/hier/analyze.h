// The analysis of the hierarchy, done once by the load: the bindings of
// the X lines along the instance paths, the copies of each definition,
// the totals of the expanded hierarchy, and the diagnostics of the
// hierarchy. See hier.h for what it gives, and search.h for how.
#pragma once

#include <cstddef>
#include <vector>

#include "query/hier/search.h"
#include "query/model.h"

namespace spice::query {

// What the load found, that the analysis reports with the totals
struct LoadFacts {
    // The Error diagnostics of the load: a statement that an error
    // skipped is not counted, and it can define a name
    std::size_t errors = 0;
    // The `.prot` regions, which are not read: a name can be defined
    // there
    std::size_t protected_regions = 0;
};

// Analyses the hierarchy of `db` into `hier`, and adds its diagnostics to
// `diags`, in this order: call cycles, X lines with no visible
// definition, port counts, `m` <= 0, element names given twice, and an
// analysis that stopped. `budget`: see `search`.
void analyze(const Database& db, const LoadFacts& facts, Hier& hier, std::vector<Diag>& diags,
             std::size_t budget = kDefaultBudget);

} // namespace spice::query
