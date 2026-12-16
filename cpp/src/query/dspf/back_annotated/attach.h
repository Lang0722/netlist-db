// The DSPF files of `.option sim_dspf` at the load (`attach_sim_dspf`):
// the names of the blocks of each file matched to the nets of its scope
// (names.h for the names below the scope, terminal.h for the pins of its
// `*|I` records), then its blocks read.
#pragma once

#include <vector>

#include "query/model.h"

namespace spice::query::dspf {

// Reads the files of the `.option sim_dspf` items of the first run into
// `db.sim_dspf`, and adds their diagnostics to `diags`. It runs after the
// analysis of the hierarchy: an instance scope is a walked path.
void attach_sim_dspf(Database& db, std::vector<Diag>& diags);

} // namespace spice::query::dspf
