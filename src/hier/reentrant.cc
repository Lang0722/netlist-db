#include "hier/reentrant.h"

#include <unordered_set>
#include <utility>

#include "netlist/level_walk.h"

namespace spice {

Reentrant::Reentrant(const Netlist& netlist) : netlist_(netlist) {
    auto add = [&](const Level& level) {
        if (&level == &netlist.top) return;
        for (const SubcktDef& def : level.subckts) inside_[subckt_key(def.name())].push_back(&def);
    };
    for_each_level(netlist.top, add);
}

// The names that the definitions of `name` call, each once
std::vector<std::string> Reentrant::callees_of(const std::string& name) const {
    std::unordered_set<std::string> callees;
    auto add = [&](const Level& level) {
        for (const ElementLine& line : level.elements) {
            if (line.kind() != RecordKind::SubcktCall) continue;
            callees.insert(subckt_key(line.text(line.subckt_call().subckt)));
        }
    };
    if (const SubcktDef* def = netlist_.top.find_subckt_key(name)) for_each_branch(def->body, add);
    const auto inside = inside_.find(name);
    if (inside != inside_.end()) {
        for (const SubcktDef* def : inside->second) for_each_branch(def->body, add);
    }
    return {callees.begin(), callees.end()};
}

// The search keeps its own stack, because a chain of calls can be long.
bool Reentrant::holds(const SubcktDef& def) {
    struct Visit {
        std::string name;
        std::vector<std::string> callees;
        std::size_t next = 0;
        bool leads = false; // to a cycle
    };
    std::vector<Visit> stack;
    // A name that is met again while it is open is on a cycle, so it is true
    // until its visit ends.
    auto open = [&](const std::string& name) {
        known_[name] = true;
        stack.push_back(Visit{name, callees_of(name)});
    };
    const std::string asked = subckt_key(def.name());
    if (known_.count(asked) == 0) open(asked);
    while (!stack.empty()) {
        Visit& visit = stack.back();
        if (visit.leads || visit.next == visit.callees.size()) {
            const bool leads = visit.leads;
            known_[visit.name] = leads;
            stack.pop_back();
            if (leads && !stack.empty()) stack.back().leads = true;
            continue;
        }
        const std::string callee = visit.callees[visit.next++];
        const auto known = known_.find(callee);
        if (known == known_.end()) {
            open(callee);
        } else if (known->second) {
            visit.leads = true;
        }
    }
    return known_[asked];
}

} // namespace spice
