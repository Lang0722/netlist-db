// The lines of an instance, their nodes and their `.connect` joins.
#include "models/instance_nodes.h"

#include "models/mos_line.h"

namespace spice {

std::vector<const ElementLine*> elements_of(const PathLevel& level) {
    return in_order(*level.level, *level.branches, &Level::elements, &BlockPlace::elements);
}

std::vector<const Item<Connect>*> connects_of(const PathLevel& level) {
    return in_order(*level.level, *level.branches, &Level::connects, &BlockPlace::connects);
}

void instance_nodes(const ElementLine& line, const InstancePath& path, const Selector& selector,
                    std::vector<std::string_view>& out) {
    if (line.kind() != RecordKind::Mosfet) return line_nodes(line, out);
    const MosLine mos = selector.read(line, path);
    for (std::size_t k = 0; k < mos.nodes(); ++k) out.push_back(mos.node(k));
}

ConnectJoins instance_joins(const std::vector<const Item<Connect>*>& statements,
                            const InstancePath& path, const SubcktDef* def,
                            const Selector& selector,
                            const std::vector<std::string_view>& more_used) {
    if (statements.empty()) return ConnectJoins();
    std::vector<std::string_view> used = more_used;
    for (const ElementLine* line : elements_of(path.back())) {
        instance_nodes(*line, path, selector, used);
    }
    return join_nodes(statements, port_names(def), used);
}

GlobalNets global_nets(const PathLevel& top, const Selector& selector) {
    std::vector<const Level*> levels = {top.level};
    levels.insert(levels.end(), top.branches->begin(), top.branches->end());
    return global_nets(levels, instance_joins(connects_of(top), {top}, nullptr, selector));
}

} // namespace spice
