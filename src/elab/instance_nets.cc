// The nets of one instance: the nodes of its lines and ports, ground,
// `.global` names and `.connect` joins.
#include "elab/instance_nets.h"

#include <algorithm>

#include "models/mos_line.h"
#include "text/chars.h"

namespace spice {

std::unordered_set<std::string> global_keys(const Level& top, const ActiveBranches& active) {
    std::unordered_set<std::string> keys;
    auto add = [&](const Level& level) {
        for (const Item<Span>& name : level.globals) {
            std::string key = node_key(name.text(*name));
            if (key != "0") keys.insert(std::move(key));
        }
    };
    add(top);
    for (const Level* branch : active.branches) add(*branch);
    return keys;
}

InstanceNets::InstanceNets(const InstancePath& path, const SubcktDef* def, bool start,
                           const Selector& selector,
                           const std::unordered_set<std::string>& globals,
                           const std::vector<std::string_view>& more_used)
    : path_(path), def_(def), start_(start), selector_(selector), globals_(globals) {
    const PathLevel& here = path.back();
    elements_ = in_order(*here.level, *here.branches, &Level::elements, &BlockPlace::elements);
    if (def != nullptr) {
        for (Span port : def->def->ports) ports_.push_back(text_of(def->file->text, port));
    }
    const std::vector<const Item<Connect>*> statements =
        in_order(*here.level, *here.branches, &Level::connects, &BlockPlace::connects);
    if (statements.empty()) return;
    std::vector<std::string_view> used = more_used;
    for (const ElementLine* line : elements_) nodes(*line, used);
    joins_ = join_nodes(statements, ports_, used);
}

void written_nodes(const ElementLine& line, std::vector<std::string_view>& out) {
    auto add = [&](Span node) {
        if (node.is_set()) out.push_back(line.text(node));
    };
    switch (line.kind()) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor:
        add(line.passive().n1);
        add(line.passive().n2);
        break;
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource:
        add(line.source().n1);
        add(line.source().n2);
        break;
    case RecordKind::Mosfet: {
        const Mosfet& m = line.mosfet();
        for (Span node : {m.nd, m.ng, m.ns, m.nb}) add(node);
        for (Span node : m.extra_nodes) add(node);
        add(m.model);
        break;
    }
    case RecordKind::Bjt:
        add(line.bjt().nc);
        add(line.bjt().nb);
        add(line.bjt().ne);
        add(line.bjt().ns);
        break;
    case RecordKind::Diode:
        add(line.diode().nplus);
        add(line.diode().nminus);
        break;
    case RecordKind::SubcktCall:
        for (Span node : line.subckt_call().nodes) add(node);
        break;
    case RecordKind::ControlledSource:
        add(line.controlled_source().n1);
        add(line.controlled_source().n2);
        for (const auto& pair : line.controlled_source().ctrl_nodes) {
            add(pair.first);
            add(pair.second);
        }
        break;
    case RecordKind::OtherElement:
        for (Span node : line.other_element().nodes) add(node);
        break;
    default: break;
    }
}

void InstanceNets::nodes(const ElementLine& line, std::vector<std::string_view>& out) const {
    if (line.kind() != RecordKind::Mosfet) {
        written_nodes(line, out);
        return;
    }
    const MosLine mos = selector_.read(line, path_);
    for (std::size_t k = 0; k < mos.nodes(); ++k) out.push_back(mos.node(k));
}

std::string InstanceNets::net_of(std::string_view node) const {
    return node_key(joins_.node_of(node));
}

bool InstanceNets::is_global(const std::string& net) const {
    if (net == "0") return false;
    if (!start_) return globals_.count(net) != 0 && ports_on(net).empty();
    if (globals_.count(net) != 0) return true;
    for (const auto& joined : joins_.joined) {
        if (globals_.count(joined.first) != 0 && node_key(joined.second) == net) return true;
    }
    return false;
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
    for (const auto& joined : joins_.joined) {
        const std::string kept = node_key(joined.second);
        for (const std::string& net : nets) {
            if (kept == net) add(joined.first);
        }
    }
    auto has_key = [&](std::string_view node) {
        for (const std::string& key : keys) {
            if (key.size() == node.size() && equals_ignore_case(key, node)) return true;
        }
        return false;
    };
    auto has_length = [&](std::size_t length) {
        for (const std::string& key : keys) {
            if (key.size() == length) return true;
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
                if (!has_length(spans[n].len)) continue;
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
