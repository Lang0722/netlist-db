// The net of a node in a definition with an included DSPF: how its `*|NET`
// blocks and the `.connect` statements of its level make one net
// (golden/NOTES.md, "`.connect`"; `connect_dspf`; not probed further).
//
// A node of a block is on the net of its first block. With `.connect`, the
// net grows to a fixed point: blocks of joined nodes, their nodes, their
// joined nets. Only a node that `.connect` names leads from one block to
// another (to all its blocks); two blocks that only share a node stay two
// nets. The first block in the file names the net.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "dspf/included.h"
#include "netlist/connect.h"

namespace spice::dspf {

struct LogicalNet {
    // Of its first block, else of its `.connect` net, else the node
    std::string name;
    const IncludedDspf* dspf = nullptr;     // null for a net with no block
    std::uint32_t block = 0;                // the first in the file
    std::vector<std::uint32_t> more_blocks; // joined by `.connect`, in file order
    // The `.connect` nets on it, by `node_key` of the name they keep, sorted
    std::vector<std::string> connected;
    // Its nodes before `.connect`, by `node_key` (the pins of each are those of
    // its `.connect` net)
    std::vector<std::string> nodes;
};

// The logical net of `node`. `dspf`: the first included DSPF of the
// definition, or null; `joins`: the `.connect` joins of its level.
LogicalNet logical_net(const IncludedDspf* dspf, const ConnectJoins& joins, std::string_view node);

// The physical view: the block named `node` with what `.connect` joins to it,
// else the node and its `.connect` net
LogicalNet physical_net(const IncludedDspf* dspf, const ConnectJoins& joins, std::string_view node);

} // namespace spice::dspf
