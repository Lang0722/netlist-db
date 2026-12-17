// The nodes of element lines, and the nets of a level after `.connect`.
#include "dspf/level_nets.h"

#include "spice/levels.h"

namespace spice::dspf {

void element_nodes(const ElementLine& line, std::vector<std::string_view>& out) {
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

LevelNets::LevelNets(const SubcktDef* def, const Level& level,
                     const std::vector<const Level*>& active) {
    std::vector<std::string_view> ports;
    if (def != nullptr) {
        for (Span port : def->def->ports) ports.push_back(text_of(def->file->text, port));
    }
    std::vector<std::string_view> used;
    for (const ElementLine* line :
         in_order(level, active, &Level::elements, &BlockPlace::elements)) {
        element_nodes(*line, used);
    }
    joins_ =
        join_nodes(in_order(level, active, &Level::connects, &BlockPlace::connects), ports, used);
    for (const std::vector<std::string_view>* names : {&ports, &used}) {
        for (std::string_view node : *names) keys_.insert(node_key(joins_.node_of(node)));
    }
}

bool LevelNets::has(std::string_view node) const {
    return keys_.count(node_key(joins_.node_of(node))) != 0;
}

} // namespace spice::dspf
