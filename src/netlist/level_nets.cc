// The nodes of element lines, and what a name of a level is.
#include "netlist/level_nets.h"

namespace spice {

using std::string_view;

void line_nodes(const ElementLine& line, std::vector<string_view>& out) {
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
    case RecordKind::Mosfet:
        add(line.mosfet().nd);
        add(line.mosfet().ng);
        add(line.mosfet().ns);
        add(line.mosfet().nb);
        break;
    case RecordKind::Bjt:
        add(line.bjt().nc);
        add(line.bjt().nb);
        add(line.bjt().ne);
        add(line.bjt().ns);
        for (Span node : line.bjt().extra_nodes) add(node);
        break;
    case RecordKind::Diode:
        add(line.diode().nplus);
        add(line.diode().nminus);
        for (Span node : line.diode().extra_nodes) add(node);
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

std::vector<string_view> port_names(const SubcktDef* def) {
    std::vector<string_view> ports;
    if (def == nullptr) return ports;
    for (Span port : def->def->ports) ports.push_back(text_of(def->file->text, port));
    return ports;
}

GlobalNets global_nets(const std::vector<const Level*>& levels, const ConnectJoins& joins) {
    GlobalNets nets;
    std::vector<string_view> names;
    for (const Level* level : levels) {
        for (const Item<Span>& name : level->globals) {
            std::string key = node_key(name.text(*name));
            if (key == "0" || !nets.net_of.emplace(key, key).second) continue;
            names.push_back(name.text(*name));
        }
    }
    for (auto& [key, net] : nets.net_of) {
        std::string kept = joins.net_of(key);
        if (kept == "0" || nets.net_of.count(kept) != 0) net = std::move(kept);
    }
    for (string_view name : names) {
        const std::string key = node_key(name);
        if (nets.net_of.at(key) == key) nets.names.push_back(name);
    }
    return nets;
}

NetKind net_kind(const std::string& key, bool has_port, const GlobalNets& globals) {
    if (has_port) return NetKind::Port;
    if (key == "0") return NetKind::Ground;
    auto global = globals.net_of.find(key);
    if (global == globals.net_of.end()) return NetKind::Local;
    return global->second == "0" ? NetKind::Ground : NetKind::Global;
}

} // namespace spice
