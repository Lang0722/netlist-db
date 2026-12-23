// The answer `analyses`: what the `.op`, `.dc`, `.ac`, `.tran` and `.temp` lines run, and what the
// output lines and the measures read of the results, with their numbers computed.
#pragma once

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// Those of the first run, in netlist order. The page is one of each of the three lists.
bool analyses(const Session& session, const Page& page, Analyses& answer, QueryError& error);

} // namespace spice::query
