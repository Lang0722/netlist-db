// The logical and physical nets of a node: blocks and `.connect` joins.
#include "dspf/logical.h"

#include <algorithm>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace spice::dspf {

namespace {

using std::string;
using std::string_view;

template <class T> bool holds(const std::vector<T>& list, const T& item) {
    return std::find(list.begin(), list.end(), item) != list.end();
}

// The `.connect` nets of a level, by `node_key`: each node joined to another
// one, and the node whose name its net keeps
class ConnectNets {
  public:
    explicit ConnectNets(const ConnectJoins& joins) {
        for (const auto& joined : joins.joined) {
            string net = node_key(joined.second);
            net_of_[joined.first] = net;
            net_of_[net] = net;
            name_[net] = joined.second;
        }
        for (const auto& node : net_of_) nodes_[node.second].push_back(node.first);
        for (auto& net : nodes_) std::sort(net.second.begin(), net.second.end());
    }

    // The net of `node`, or null when `.connect` joins it to no other node
    const string* net_of(const string& node) const {
        const auto found = net_of_.find(node);
        return found == net_of_.end() ? nullptr : &found->second;
    }
    string_view name(const string& net) const { return name_.at(net); }
    const std::vector<string>& nodes(const string& net) const { return nodes_.at(net); }

  private:
    std::unordered_map<string, string> net_of_;
    std::unordered_map<string, string_view> name_;
    std::unordered_map<string, std::vector<string>> nodes_;
};

// A node that no block holds: its `.connect` net, or itself
LogicalNet node_net(const ConnectNets& nets, string_view node) {
    LogicalNet net;
    const string key = node_key(node);
    if (const string* joined = nets.net_of(key)) {
        net.name = string(nets.name(*joined));
        net.connected.push_back(*joined);
    } else {
        net.name = string(node);
    }
    net.nodes.push_back(key);
    return net;
}

// One block with no `.connect`
LogicalNet block_net(const IncludedDspf& dspf, std::uint32_t block) {
    LogicalNet net;
    net.name = dspf.block(block).net.name;
    net.dspf = &dspf;
    net.block = block;
    for (const string_view node : dspf.nodes_of(block)) net.nodes.push_back(node_key(node));
    return net;
}

// The net of `node` (and of the block `start`, when given) at a level with
// `.connect`: the fixed point that logical.h describes.
LogicalNet joined_blocks(const IncludedDspf& dspf, const ConnectNets& nets, string_view node,
                         std::optional<std::uint32_t> start) {
    // Each node once, by key; `follow`: its first block is on the net
    struct Node {
        string key;
        bool follow;
    };
    std::vector<Node> nodes = {{node_key(node), !start}};
    std::unordered_set<string> seen = {nodes[0].key};
    std::vector<std::uint32_t> blocks;
    std::vector<string> connected;
    auto add_block = [&](std::uint32_t block) {
        if (holds(blocks, block)) return;
        blocks.push_back(block);
        for (const string_view name : dspf.nodes_of(block)) {
            string key = node_key(name);
            if (seen.insert(key).second) nodes.push_back({std::move(key), false});
        }
    };
    if (start) add_block(*start);
    for (std::size_t at = 0; at < nodes.size(); ++at) {
        const Node here = nodes[at];
        const string* net = nets.net_of(here.key);
        const bool named = net != nullptr;
        if (named && !holds(connected, *net)) {
            for (const string& other : nets.nodes(*net)) {
                if (seen.insert(other).second) nodes.push_back({other, true});
            }
            connected.push_back(*net);
        }
        // A node that `.connect` names leads to all its blocks, so the net
        // does not depend on which node is asked.
        std::uint32_t first = 0;
        if ((here.follow || named) && dspf.first_block_of(here.key, first)) add_block(first);
        if (named) {
            for (const std::uint32_t block : dspf.later_blocks_of(here.key)) add_block(block);
        }
    }
    if (blocks.empty()) return node_net(nets, node);
    std::sort(blocks.begin(), blocks.end());
    std::sort(connected.begin(), connected.end());
    LogicalNet net;
    net.dspf = &dspf;
    net.block = blocks.front();
    net.more_blocks.assign(blocks.begin() + 1, blocks.end());
    net.name = dspf.block(net.block).net.name;
    net.connected = std::move(connected);
    for (Node& n : nodes) net.nodes.push_back(std::move(n.key));
    return net;
}

} // namespace

LogicalNet logical_net(const IncludedDspf* dspf, const ConnectJoins& joins, string_view node) {
    const ConnectNets nets(joins);
    if (dspf == nullptr) return node_net(nets, node);
    if (!joins.joined.empty()) return joined_blocks(*dspf, nets, node, std::nullopt);
    std::uint32_t block = 0;
    return dspf->first_block_of(node, block) ? block_net(*dspf, block) : node_net(nets, node);
}

LogicalNet physical_net(const IncludedDspf* dspf, const ConnectJoins& joins, string_view node) {
    const ConnectNets nets(joins);
    std::uint32_t block = 0;
    if (dspf == nullptr || !dspf->block_named(node, block)) return node_net(nets, node);
    if (!joins.joined.empty()) return joined_blocks(*dspf, nets, node, block);
    return block_net(*dspf, block);
}

} // namespace spice::dspf
