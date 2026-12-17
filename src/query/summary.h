// The answer `summary`: an overview of the deck, its hierarchy from the root
// (hier/facts.h), its diagnostics and its DSPF files.
#pragma once

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

Summary summary(const Session& session);

} // namespace spice::query
