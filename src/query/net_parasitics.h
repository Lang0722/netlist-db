// The parasitics of a net in `net_info`: the `*|NET` block of the net in an
// included DSPF of its definition or in a `.option sim_dspf` file of its
// scope, else a block found at another level of the path asked (a net that
// ports join to a net above, or a net that a file names by its path below a
// scope above).
#pragma once

#include "query/answers.h"
#include "query/nets.h"

namespace spice::query {

// False when no block gives the net its parasitics
bool net_parasitics(NetQuestion& question, const NetChain& chain, const InstanceView& view,
                    const FoundNet& found, Parasitics& parasitics);

} // namespace spice::query
