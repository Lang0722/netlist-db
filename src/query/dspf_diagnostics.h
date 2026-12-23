// The diagnostics of the DSPF files of a load: the included ones, then those of
// `.option sim_dspf`. They come after those of the deck (query/diagnostics.h).
#pragma once

#include <vector>

#include "query/session.h"

namespace spice::query {

std::vector<Diag> dspf_diagnostics(const Session& session);

} // namespace spice::query
