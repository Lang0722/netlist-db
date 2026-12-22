// The subckts that an instance path can re-enter, by the names they call.
#include "hier/count/reentrant.h"

#include <string>
#include <unordered_map>
#include <vector>

#include "hier/roots.h"
#include "netlist/level_walk.h"

namespace spice {

namespace {

// By subckt: the subckts its lines call, both as `subckt_key` gives them.
using Callees = std::unordered_set<std::string>;
using Calls = std::unordered_map<std::string, Callees>;

Calls calls_of(const std::vector<const SubcktDef*>& defs) {
    Calls calls;
    for (const SubcktDef* def : defs) {
        Callees& called = calls[subckt_key(def->name())];
        for_each_branch(def->body, [&](const Level& level) {
            for (const ElementLine& line : level.elements) {
                if (line.kind() != RecordKind::SubcktCall) continue;
                called.insert(subckt_key(line.text(line.subckt_call().subckt)));
            }
        });
    }
    return calls;
}

// The names on a cycle or leading to one. The search keeps its own stack,
// because a chain of calls can be long.
std::unordered_set<std::string> names_that_reach_a_cycle(const Calls& calls) {
    struct Visit {
        const std::string* name;
        Callees::const_iterator next, end;
    };
    std::unordered_set<std::string> open, done, reaching;
    for (const auto& start : calls) {
        if (done.count(start.first) != 0) continue;
        open.insert(start.first);
        std::vector<Visit> stack{Visit{&start.first, start.second.begin(), start.second.end()}};
        while (!stack.empty()) {
            Visit& visit = stack.back();
            const std::string& name = *visit.name;
            if (visit.next == visit.end) {
                open.erase(name);
                done.insert(name);
                bool reaches = reaching.count(name) != 0;
                stack.pop_back();
                if (reaches && !stack.empty()) reaching.insert(*stack.back().name);
                continue;
            }
            const std::string& callee = *visit.next++;
            if (open.count(callee) != 0 || reaching.count(callee) != 0) {
                reaching.insert(name);
            } else if (done.count(callee) == 0) {
                auto found = calls.find(callee);
                if (found == calls.end()) continue;
                open.insert(callee);
                stack.push_back(Visit{&found->first, found->second.begin(), found->second.end()});
            }
        }
    }
    return reaching;
}

} // namespace

std::unordered_set<const SubcktDef*> reentrant_subckts(const Netlist& netlist) {
    const std::vector<const SubcktDef*> defs = all_definitions(netlist);
    std::unordered_set<std::string> reaching = names_that_reach_a_cycle(calls_of(defs));
    std::unordered_set<const SubcktDef*> reentrant;
    for (const SubcktDef* def : defs) {
        if (reaching.count(subckt_key(def->name())) != 0) reentrant.insert(def);
    }
    return reentrant;
}

} // namespace spice
