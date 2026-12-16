// The net of a node in a definition with an included DSPF: the one place
// that decides how its `*|NET` blocks and its `.connect` statements make
// one net (`logical_net`, `physical_net`).
//
// With no included DSPF, the net of a node is the one that `DefNets`
// gives (ground, the `.connect` net, or the node). With one, a node of a
// block is on the logical net of the block (the first block that names
// it, `IncludedDspf::by_node`), which holds every node of the block. With
// `.connect` statements too, a block and a joined net that share a node
// are one net, whichever of its nodes is asked: the net holds the first
// block of the node asked, every block of every node that a joined net of
// it holds, the nodes of those blocks, and the joined nets of those
// nodes, until nothing is added. Only a node that `.connect` names leads
// from a block to another one (to every block that holds it, not only the
// first: `IncludedDspf::later_blocks`): two blocks that only share a node
// stay two nets, as with no `.connect`. The net takes the key and the
// name of its first block in the file; each other block keeps its own
// parasitics, which a caveat gives (`joined_blocks_caveat`). None of this
// was probed in HSPICE.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "query/answers.h"
#include "query/dspf/files.h"
#include "query/model.h"
#include "query/name_set.h"
#include "query/netkey.h"

namespace spice::query::dspf {

// The net of a node (see above)
class LogicalNet {
  public:
    LogicalNet() = default;
    // The net of the node with the key `key` that no block holds: its
    // `.connect` net, or itself
    LogicalNet(const DefNets& nets, std::uint32_t key);
    // The net of the block `block` of `dspf` in a definition with no
    // `.connect` (`key`: the key of the node asked, for a block whose
    // name the deck does not have)
    LogicalNet(const IncludedDspf& dspf, std::uint32_t block, std::uint32_t key);
    // The net of the blocks `blocks` of `dspf` (sorted, at least one),
    // which `.connect` joins: its nodes are `nodes`, its `.connect` nets
    // `connected`, and `key` the key of the node asked.
    LogicalNet(const DefNets& nets, const IncludedDspf& dspf,
               const std::vector<std::uint32_t>& blocks, std::vector<std::uint32_t> nodes,
               std::vector<std::uint32_t> connected, std::uint32_t key);

    // Its key: that of its first block when it has one, else of its
    // `.connect` net or of the node
    std::uint32_t key = kNoKey;
    // The included DSPF of the definition, and the block of the net
    // there, the first in the file; `dspf` is null for a net with no
    // block
    const IncludedDspf* dspf = nullptr;
    std::uint32_t block = 0;
    // The other blocks that `.connect` joins to it, in file order
    std::vector<std::uint32_t> more_blocks;
    // The keys of the `.connect` nets that it holds, sorted
    std::vector<std::uint32_t> connected;

    // The keys of its nodes, before `.connect` (the pins of each are
    // those of its `.connect` net)
    View<std::uint32_t> nodes() const;

  private:
    // Its nodes are one of: those of its block alone (held by the load),
    // those that blocks and `.connect` join, or one node
    const std::vector<std::uint32_t>* of_block_ = nullptr;
    std::vector<std::uint32_t> joined_;
    std::uint32_t node_ = kNoKey;
};

// The logical net of the node with the key `key` (before `.connect`) in
// the definition of `nets`
LogicalNet logical_net(const Database& db, const DefNets& nets, std::uint32_t key);

// The net of the node with the key `key` as written (the physical view):
// the block that it names (see `block_net`); else the node and its
// `.connect` net
LogicalNet physical_net(const Database& db, const DefNets& nets, std::uint32_t key);

// The logical net of the block `block` of `dspf`, the included DSPF of
// the definition of `nets`, with what `.connect` joins to it (`key`: the
// key of the node asked)
LogicalNet block_net(const Database& db, const DefNets& nets, const IncludedDspf& dspf,
                     std::uint32_t block, std::uint32_t key);

// The places of the ports of the definition of `nets` on the net with the
// key `key`, in order, as `view` reads the nets: in the logical view, the
// ports whose logical net it is (a port that is a node of a DSPF net is
// on that net); in the physical view, those whose node, or `.connect`
// net, it is. `net_info` and `trace_net` both ask this.
std::vector<std::size_t> ports_on_net(const Database& db, const DefNets& nets, NetView view,
                                      std::uint32_t key);

// Adds to `nodes` (the nodes whose parasitic lines the physical view
// lists) the nodes of the other blocks of `net` and the nodes that
// `.connect` joins to a node of `nodes`.
bool add_joined_nodes(const Database& db, const DefNets& nets, const LogicalNet& net,
                      NameSet& nodes, QueryError& error);

// The caveat of a net that holds more than one block: the parasitics of
// the answer are those of its first block, and each other block has its
// own. Empty for any other net.
std::string joined_blocks_caveat(const LogicalNet& net);

} // namespace spice::query::dspf
