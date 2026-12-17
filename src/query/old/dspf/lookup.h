// The `*|NET` block of a net asked below the level where a DSPF has it: a
// net that crosses levels has one block, under its top-most name (golden
// `hier_net_from_above`).
#pragma once

#include <cstdint>
#include <vector>

#include "query/answers.h"
#include "query/old/model.h"
#include "query/old/nets/chain.h"

namespace spice::query::old::dspf {

// For the net `key` of the last instance of `levels` (the chain from the
// root), when that level has no block of its own. From the level asked up:
// the block of the net by its path below each DSPF scope above, then the
// same for the parent's net that a port joins it to (not ground, not a
// `.global` name). A net on two ports goes up through both, in port order;
// the first block found answers.
bool parasitics_above(const Database& db, const std::vector<ChainLevel>& levels,
                      std::uint32_t key, Parasitics& parasitics);

} // namespace spice::query::old::dspf
