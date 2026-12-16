#include "models/usage/reentrant.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace spice {

namespace {

// The names that the lines of each subckt call, by the name of the
// subckt, both as `subckt_key` gives them
using Callees = std::unordered_set<std::string>;
using Calls = std::unordered_map<std::string, Callees>;

// Adds to `defs` the subckts of `level` and of its branches, and to
// `calls` the names that the lines of each one call. `owner`: the name of
// the subckt that `level` is in, or null at the top level.
void collect_calls(const Level& level, const std::string* owner,
                   std::vector<const SubcktDef*>& defs, Calls& calls) {
    if (owner != nullptr && !level.elements.empty()) {
        Callees& called = calls[*owner];
        for (const ElementLine& line : level.elements) {
            if (line.kind() != RecordKind::SubcktCall) continue;
            called.insert(subckt_key(line.text(line.subckt_call().subckt)));
        }
    }
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) {
            collect_calls(branch.level, owner, defs, calls);
        }
    }
    for (const SubcktDef& def : level.subckts) {
        defs.push_back(&def);
        std::string name = subckt_key(def.name());
        collect_calls(def.body, &name, defs, calls);
    }
}

// The names of `calls` that are on a cycle or lead to one. The search
// keeps its own stack, because a chain of calls can be long.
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

std::unordered_set<const SubcktDef*> reentrant_subckts(const Level& top) {
    std::vector<const SubcktDef*> defs;
    Calls calls;
    collect_calls(top, nullptr, defs, calls);
    std::unordered_set<std::string> reaching = names_that_reach_a_cycle(calls);
    std::unordered_set<const SubcktDef*> reentrant;
    for (const SubcktDef* def : defs) {
        if (reaching.count(subckt_key(def->name())) != 0) reentrant.insert(def);
    }
    return reentrant;
}

} // namespace spice
