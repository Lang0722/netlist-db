#include "query/dspf/logical.h"

#include <algorithm>
#include <unordered_set>
#include <utility>

#include "query/dspf/reread.h"
#include "query/show.h"

namespace spice::query::dspf {

namespace {

using std::string;

bool holds(const std::vector<std::uint32_t>& list, std::uint32_t item) {
    return std::find(list.begin(), list.end(), item) != list.end();
}

// The net of the node with the key `key` (and of the block `start`, when
// `has_start`) in `dspf`, in a definition whose `.connect` statements
// join nodes: the blocks and the joined nets that share a node, as the
// doc of logical.h says.
LogicalNet joined_blocks(const Database& db, const DefNets& nets, const IncludedDspf& dspf,
                         std::uint32_t key, bool has_start, std::uint32_t start) {
    // Each node once, before `.connect`; `follow`: its first block is on
    // the net
    struct Node {
        std::uint32_t key;
        bool follow;
    };
    std::vector<Node> nodes = {{key, !has_start}};
    std::unordered_set<std::uint32_t> seen = {key};
    std::vector<std::uint32_t> blocks;
    std::vector<std::uint32_t> connected;
    auto add_block = [&](std::uint32_t block) {
        if (holds(blocks, block)) return;
        blocks.push_back(block);
        for (const std::uint32_t node : dspf.blocks.nets[block].nodes) {
            if (seen.insert(node).second) nodes.push_back({node, false});
        }
    };
    if (has_start) add_block(start);
    for (std::size_t at = 0; at < nodes.size(); ++at) {
        const Node node = nodes[at];
        const std::uint32_t joined = nets.joined(node.key);
        const ConnectedNet* named = nets.connected(joined);
        if (named != nullptr && !holds(connected, joined)) {
            connected.push_back(joined);
            for (const Sym other : named->nodes) {
                const std::uint32_t other_key = net_key(db, other);
                if (seen.insert(other_key).second) nodes.push_back({other_key, true});
            }
        }
        // the node asked, and a node that `.connect` names, lead to its
        // first block; a node that `.connect` names also to its later
        // blocks, so the blocks of the net do not depend on which of its
        // nodes is asked
        std::uint32_t first = 0;
        if ((node.follow || named != nullptr) && dspf.by_node.find(node.key, first)) {
            add_block(first);
        }
        const auto later = dspf.later_blocks.find(node.key);
        if (named != nullptr && later != dspf.later_blocks.end()) {
            for (const std::uint32_t block : later->second) add_block(block);
        }
    }
    if (blocks.empty()) return LogicalNet(nets, key);
    std::sort(blocks.begin(), blocks.end());
    std::sort(connected.begin(), connected.end());
    std::vector<std::uint32_t> keys;
    for (const Node& node : nodes) keys.push_back(node.key);
    return LogicalNet(nets, dspf, blocks, std::move(keys), std::move(connected), key);
}

} // namespace

LogicalNet::LogicalNet(const DefNets& nets, std::uint32_t node)
    : key(nets.joined(node)), node_(node) {
    if (nets.connected(key) != nullptr) connected.push_back(key);
}

LogicalNet::LogicalNet(const IncludedDspf& dspf_, std::uint32_t block_, std::uint32_t node)
    : dspf(&dspf_), block(block_), of_block_(&dspf_.blocks.nets[block_].nodes) {
    const std::uint32_t own = dspf_.blocks.nets[block_].key;
    key = own != kNoKey ? own : node;
}

LogicalNet::LogicalNet(const DefNets& nets, const IncludedDspf& dspf_,
                       const std::vector<std::uint32_t>& blocks, std::vector<std::uint32_t> nodes,
                       std::vector<std::uint32_t> connected_, std::uint32_t node)
    : dspf(&dspf_),
      block(blocks.front()),
      more_blocks(blocks.begin() + 1, blocks.end()),
      connected(std::move(connected_)),
      joined_(std::move(nodes)) {
    const std::uint32_t own = dspf_.blocks.nets[block].key;
    if (own != kNoKey) {
        key = own;
    } else {
        key = connected.empty() ? nets.joined(node) : connected.front();
    }
}

View<std::uint32_t> LogicalNet::nodes() const {
    if (of_block_ != nullptr) return {of_block_->data(), of_block_->data() + of_block_->size()};
    if (!joined_.empty()) return {joined_.data(), joined_.data() + joined_.size()};
    return {&node_, &node_ + 1};
}

LogicalNet logical_net(const Database& db, const DefNets& nets, std::uint32_t key) {
    const IncludedDspf* dspf = included_dspf(db, nets.def());
    if (dspf == nullptr) return LogicalNet(nets, key);
    if (nets.has_connect()) return joined_blocks(db, nets, *dspf, key, false, 0);
    std::uint32_t block = 0;
    return dspf->by_node.find(key, block) ? LogicalNet(*dspf, block, key) : LogicalNet(nets, key);
}

LogicalNet physical_net(const Database& db, const DefNets& nets, std::uint32_t key) {
    const IncludedDspf* dspf = included_dspf(db, nets.def());
    std::uint32_t block = 0;
    if (dspf == nullptr || !dspf->blocks.by_name.find(key, block)) return LogicalNet(nets, key);
    return block_net(db, nets, *dspf, block, key);
}

LogicalNet block_net(const Database& db, const DefNets& nets, const IncludedDspf& dspf,
                     std::uint32_t block, std::uint32_t key) {
    if (nets.has_connect()) return joined_blocks(db, nets, dspf, key, true, block);
    return LogicalNet(dspf, block, key);
}

std::vector<std::size_t> ports_on_net(const Database& db, const DefNets& nets, NetView view,
                                      std::uint32_t key) {
    // with no included DSPF, the logical net of a port is its `.connect`
    // net: no work per port
    if (view == NetView::Physical || included_dspf(db, nets.def()) == nullptr) {
        return nets.ports_on(key);
    }
    const std::vector<Sym>& ports = db.def(nets.def()).ports;
    std::vector<std::size_t> on_net;
    for (std::size_t p = 0; p < ports.size(); ++p) {
        if (logical_net(db, nets, net_key(db, ports[p])).key == key) on_net.push_back(p);
    }
    return on_net;
}

bool add_joined_nodes(const Database& db, const DefNets& nets, const LogicalNet& net,
                      NameSet& nodes, QueryError& error) {
    if (!nets.has_connect()) return true;
    for (const std::uint32_t block : net.more_blocks) {
        if (!block_nodes(*net.dspf, block, nodes, error)) return false;
    }
    std::vector<Sym> joined;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        Sym node;
        if (!db.names.find(nodes.name(i), node)) continue;
        const ConnectedNet* connected = nets.connected(nets.key(node));
        if (connected == nullptr) continue;
        joined.insert(joined.end(), connected->nodes.begin(), connected->nodes.end());
    }
    for (const Sym node : joined) nodes.add(db.name(node));
    return true;
}

string joined_blocks_caveat(const LogicalNet& net) {
    if (net.dspf == nullptr || net.more_blocks.empty()) return {};
    const DspfBlocks& blocks = net.dspf->blocks;
    const string first = ticked(blocks.nets[net.block].name);
    std::vector<string> others;
    for (const std::uint32_t block : net.more_blocks) {
        const DspfNet& other = blocks.nets[block];
        others.push_back(ticked(other.name) + " (" + std::to_string(other.r.count) + " R, " +
                         std::to_string(other.c.count) + " C)");
    }
    return "`.connect` joins nodes of the DSPF nets " + first + ", " + join(others, ", ") +
           " (their `*|NET` blocks in " + ticked(blocks.file) +
           ") into this net: the answer lists the pins of all their nodes, and `parasitics` is "
           "the block of " +
           first + " only; the others have their own parasitics (not probed)";
}

} // namespace spice::query::dspf
