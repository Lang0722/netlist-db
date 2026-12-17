// Readers of the hierarchy analysis.
#include "query/old/hier.h"

#include <algorithm>

namespace spice::query::old {

Copies sum(Copies a, Copies b) {
    using Kind = Copies::Kind;
    if (a.has_count() && b.has_count()) {
        std::uint64_t total = a.count + b.count;
        return total < a.count ? Copies::none(Kind::Overflow) : Copies::of(total);
    }
    // The reason that says most wins; an unused definition adds nothing.
    for (Kind why : {Kind::Cycle, Kind::Overflow, Kind::NoRoot, Kind::TooLarge}) {
        if (a.kind == why || b.kind == why) return Copies::none(why);
    }
    return a.kind == Kind::Inactive ? b : a;
}

bool Hier::reached(DefId def) const {
    return def.index < defs.size() && defs[def.index].first_node < reached_nodes;
}

bool Hier::binding_node(std::uint32_t node) const {
    return node < reached_nodes || !reached(nodes[node].def);
}

std::uint32_t Hier::next_binding_node(std::uint32_t node) const {
    // The reached nodes of a definition come first in its list.
    std::uint32_t next = nodes[node].next;
    return next != kNoNode && binding_node(next) ? next : kNoNode;
}

std::size_t Hier::binding_nodes(DefId def) const {
    std::size_t count = 0;
    for (std::uint32_t n = first_node(def); n != kNoNode; n = next_binding_node(n)) ++count;
    return count;
}

bool Hier::dup_element(DefId def, Sym name) const {
    return std::binary_search(dup_elements.begin(), dup_elements.end(), std::make_pair(def, name));
}

std::size_t Hier::dup_element_names(DefId def) const {
    auto of_def = [](const std::pair<DefId, Sym>& entry, DefId id) { return entry.first < id; };
    auto first = std::lower_bound(dup_elements.begin(), dup_elements.end(), def, of_def);
    auto last = first;
    while (last != dup_elements.end() && last->first == def) ++last;
    return static_cast<std::size_t>(last - first);
}

} // namespace spice::query::old
