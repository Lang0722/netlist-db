// The net of a node in a definition with an included DSPF: the one place
// that decides how its `*|NET` blocks and `.connect` statements make one net
// (golden/NOTES.md, "`.connect`"; not probed in HSPICE).
//
// A node of a block is on the net of its first block. With `.connect`, the
// net grows to a fixed point: blocks of joined nodes, their nodes, their
// joined nets. Only a node that `.connect` names leads from one block to
// another (to all its blocks, `IncludedDspf::later_blocks`); two blocks that
// only share a node stay two nets. The first block in the file names the net.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "query/answers.h"
#include "query/old/dspf/files.h"
#include "query/old/model.h"
#include "text/name_set.h"
#include "query/old/netkey.h"

namespace spice::query::old::dspf {

class LogicalNet {
  public:
    LogicalNet() = default;
    // A node that no block holds: its `.connect` net, or itself
    LogicalNet(const DefNets& nets, std::uint32_t key);
    // A block in a definition with no `.connect`; `key`, of the node
    // asked, serves a block whose name the deck does not have
    LogicalNet(const IncludedDspf& dspf, std::uint32_t block, std::uint32_t key);
    // Blocks that `.connect` joins (sorted, at least one)
    LogicalNet(const DefNets& nets, const IncludedDspf& dspf,
               const std::vector<std::uint32_t>& blocks, std::vector<std::uint32_t> nodes,
               std::vector<std::uint32_t> connected, std::uint32_t key);

    // Of its first block, else of its `.connect` net or of the node
    std::uint32_t key = kNoKey;
    const IncludedDspf* dspf = nullptr;     // null for a net with no block
    std::uint32_t block = 0;                // the first in the file
    std::vector<std::uint32_t> more_blocks; // joined by `.connect`, file order
    std::vector<std::uint32_t> connected;   // `.connect` net keys, sorted

    // Before `.connect` (the pins of each are those of its `.connect` net)
    View<std::uint32_t> nodes() const;

  private:
    // One of: the nodes of its block alone (held by the load), the joined
    // ones, or one node
    const std::vector<std::uint32_t>* of_block_ = nullptr;
    std::vector<std::uint32_t> joined_;
    std::uint32_t node_ = kNoKey;
};

// `key`: before `.connect`
LogicalNet logical_net(const Database& db, const DefNets& nets, std::uint32_t key);

// The physical view: the block that the node names, else the node and its
// `.connect` net
LogicalNet physical_net(const Database& db, const DefNets& nets, std::uint32_t key);

// With what `.connect` joins to the block
LogicalNet block_net(const Database& db, const DefNets& nets, const IncludedDspf& dspf,
                     std::uint32_t block, std::uint32_t key);

// The ports on the net, in order: in the logical view those whose logical
// net it is, in the physical view those whose node or `.connect` net it is.
std::vector<std::size_t> ports_on_net(const Database& db, const DefNets& nets, NetView view,
                                      std::uint32_t key);

// Adds the nodes of the other blocks of `net` and those that `.connect`
// joins to `nodes`.
bool add_joined_nodes(const Database& db, const DefNets& nets, const LogicalNet& net,
                      NameSet& nodes, QueryError& error);

// For a net of more than one block: the answer has the first block's
// parasitics. Empty otherwise.
std::string joined_blocks_caveat(const LogicalNet& net);

} // namespace spice::query::old::dspf
