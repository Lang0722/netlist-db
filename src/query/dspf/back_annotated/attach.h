// The DSPF files of `.option sim_dspf`, read at the load: block names
// matched to the nets of the scope (names.h, terminal.h), then the blocks.
#pragma once

#include <vector>

#include "query/model.h"

namespace spice::query::dspf {

// Into `db.sim_dspf`, for the first run. Runs after the hierarchy
// analysis: an instance scope is a walked path.
void attach_sim_dspf(Database& db, std::vector<Diag>& diags);

} // namespace spice::query::dspf
