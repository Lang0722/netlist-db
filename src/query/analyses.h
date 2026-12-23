// The answer `analyses`: what the `.op`, `.dc`, `.ac`, `.tran` and `.temp` lines run, with their
// numbers computed.
#pragma once

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// Those of the first run, in netlist order
bool analyses(const Session& session, const Page& page, Analyses& answer, QueryError& error);

} // namespace spice::query
