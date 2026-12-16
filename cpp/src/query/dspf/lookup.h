// The `*|NET` block of a net asked below the level where a DSPF has it
// (`parasitics_above`): a block that a back-annotated file names by a
// path below its scope (`XB0/mid`), and the block of the net above that
// the ports of the instances on the chain join the net to (a net that
// crosses levels has one block, under its top-most name).
#pragma once

#include <cstdint>
#include <vector>

#include "query/answers.h"
#include "query/model.h"
#include "query/nets/chain.h"

namespace spice::query::dspf {

// Sets `parasitics` to those of the net with the key `key` of the last
// instance of `levels` (the chain from the root) that the level asked
// does not give itself (`net_parasitics`).
//
// From the level asked up: the block of the net under each scope of a
// DSPF above it (by its path below that scope), then the same for the
// nets of the parent that the ports join it to, while it is a port (not
// ground, not a `.global` name), with the block of the parent's own net
// first. A net on two ports (two ports that `.connect` joins) goes up
// through both, in port order, and the first block found answers. The
// answer says where the file has the net (`Parasitics::dspf_net`).
bool parasitics_above(const Database& db, const std::vector<ChainLevel>& levels,
                      std::uint32_t key, Parasitics& parasitics);

} // namespace spice::query::dspf
