// The nets of one instance: the nodes of its lines and ports, ground,
// `.global` names and `.connect` joins.
#include "elab/instance_nets.h"

#include <algorithm>
#include <utility>

#include "models/instance_nodes.h"
#include "models/selector.h"
#include "netlist/connect.h"
#include "netlist/level_nets.h"
#include "text/chars.h"

namespace spice {

InstanceNets::InstanceNets(const InstancePath& path, const SubcktDef* def, bool start,
                           const Selector& selector, const GlobalNets& globals,
                           ConnectJoins joins)
    : path_(path), start_(start), selector_(selector), globals_(globals),
      elements_(elements_of(path.back())),
      ports_(port_names(def)), joins_(std::move(joins)) {}

void InstanceNets::nodes(const ElementLine& line, std::vector<std::string_view>& out) const {
    instance_nodes(line, path_, selector_, out);
}

const std::string& InstanceNets::shared_net(const std::string& key) const {
    if (globals_.net_of.empty() || has_port(key)) return key;
    auto global = globals_.net_of.find(key);
    if (global == globals_.net_of.end() || has_port(global->second)) return key;
    return global->second;
}

std::string InstanceNets::net_of(std::string_view node) const {
    return shared_net(joins_.net_of(node));
}

bool InstanceNets::has_port(const std::string& net) const {
    if (start_) return false;
    for (std::string_view port : ports_) {
        if (joins_.net_of(port) == net) return true;
    }
    return false;
}

NetKind InstanceNets::kind(const std::string& net) const {
    return net_kind(net, has_port(net), globals_);
}

std::vector<std::size_t> InstanceNets::ports_on(const std::string& net) const {
    std::vector<std::size_t> on;
    for (std::size_t k = 0; k < ports_.size(); ++k) {
        if (net_of(ports_[k]) == net) on.push_back(k);
    }
    return on;
}

std::vector<LinePin> InstanceNets::pins_on(const std::vector<std::string>& nets) const {
    // The keys of the nodes on `nets` (ground names aside); few, so a node is
    // compared with each, which reads no more than its length when it differs
    std::vector<std::string> keys;
    bool ground = false;
    auto add = [&](const std::string& key) {
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(key);
    };
    for (const std::string& net : nets) {
        if (net == "0") {
            ground = true;
        } else {
            add(net);
        }
    }
    // The names that `.connect`, here or at the top level, puts on them
    auto add_joined = [&](const std::string& key) {
        const std::string net = net_of(key);
        if (net != key && std::find(nets.begin(), nets.end(), net) != nets.end()) add(key);
    };
    for (const auto& joined : joins_.joined) add_joined(joined.first);
    for (const auto& global : globals_.net_of) {
        if (global.first != global.second) add_joined(global.first);
    }
    auto has_key = [&](std::string_view node) {
        for (const std::string& key : keys) {
            if (key.size() <= node.size() && same_name(key, node)) return true;
        }
        return false;
    };
    // (a name with a `\` is longer than its key)
    auto has_length = [&](const SourceFile& file, std::size_t length) {
        for (const std::string& key : keys) {
            if (key.size() == length || (file.has_backslash && key.size() < length)) return true;
        }
        return false;
    };
    std::vector<LinePin> pins;
    std::vector<std::string_view> written;
    for (std::size_t e = 0; e < elements_.size(); ++e) {
        const ElementLine& line = *elements_[e];
        written.clear();
        if (line.kind() == RecordKind::SubcktCall && !ground) {
            // most lines of the upper levels: no node read unless its length fits
            const std::vector<Span>& spans = line.subckt_call().nodes;
            for (std::size_t n = 0; n < spans.size(); ++n) {
                if (!has_length(*line.file, spans[n].len)) continue;
                const std::string_view node = line.text(spans[n]);
                if (has_key(node) && !is_ground_name(node)) {
                    pins.push_back({static_cast<std::uint32_t>(e), static_cast<std::uint32_t>(n)});
                }
            }
            continue;
        }
        nodes(line, written);
        for (std::size_t n = 0; n < written.size(); ++n) {
            const bool keyed = has_key(written[n]);
            if (!keyed && !ground) continue;
            if (is_ground_name(written[n]) ? ground : keyed) {
                pins.push_back({static_cast<std::uint32_t>(e), static_cast<std::uint32_t>(n)});
            }
        }
    }
    return pins;
}

} // namespace spice
