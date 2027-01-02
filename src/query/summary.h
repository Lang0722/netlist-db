// The answer `summary`: an overview of the deck, its hierarchy from the root
// (elab/facts.h), its diagnostics and its DSPF files.
#pragma once

#include <vector>

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

Summary summary(const Session& session);
// Its DSPF files alone, those that are included first
std::vector<DspfFile> dspf_files(const Session& session);

} // namespace spice::query
