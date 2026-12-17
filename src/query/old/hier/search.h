// The search of the graph of nodes (definition, context): the contexts, the
// bindings of the X lines, the finish order of the nodes, and the call cycles.
// A cycle is one definition twice on one instance path, even when the inner
// instance binds elsewhere and the expansion would end (golden `hier_reentry`),
// so the search also looks for a node that reaches another node of its
// definition (reentry.cc). Nested definitions used in very many combinations
// go over the budget: the search stops, and the answers say so.
#pragma once

#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>

#include "query/old/hier/tables.h"
#include "query/old/model.h"

namespace spice::query::old {

// The most call cycles reported, each once
constexpr std::size_t kMaxCycles = 20;
// The most search-stack steps read to report cycles (a cycle found again
// through another X line costs its length too)
constexpr std::size_t kMaxCycleSteps = 1000000;

// Where the search is with one node
struct NodeState {
    enum class Visit : std::uint8_t { New, OnStack, Done };

    std::uint32_t context = 0;
    std::uint32_t stack_pos = 0; // valid while on the search stack
    Visit visit = Visit::New;
    // The first node of a cycle of nodes, or it reaches another node of its
    // definition
    bool cyclic = false;
};

// One step of a call cycle: the X line `elem` of the definition `def`
struct CycleStep {
    DefId def;
    std::uint32_t elem = 0;
};

// A call cycle, from a node of the first definition back to that definition
struct CycleReport {
    std::vector<CycleStep> steps;
    // The cycle is on an instance path when the root reaches this node
    std::uint32_t first = kNoNode;
};

// The reported call cycles, each once by its set of definitions
class CycleLog {
  public:
    std::vector<CycleReport> cycles;
    // Over kMaxCycles or kMaxCycleSteps: there can be more cycles
    bool more = false;

    // Counts `steps` more steps read. False when no more cycle can be reported.
    bool may_report(std::size_t steps);
    // Skipped when a cycle through the same definitions is reported
    void report(std::vector<CycleStep> steps, std::uint32_t first);

  private:
    std::set<std::vector<DefId>> def_sets_;
    std::size_t steps_ = 0;
};

// An X line of a node with no visible definition
struct Unbound {
    std::uint32_t node = 0;
    std::uint32_t elem = 0; // in the elements of the definition of `node`
};

struct Searched {
    DefTable defs;
    // By definition: see `DefHier::scoped` and `DefHier::hot`
    std::vector<bool> scoped;
    std::vector<bool> hot;
    // By name that some X line calls: the definitions that nest a
    // definition of that name
    DefsByName nested_in;
    std::vector<HierNode> nodes;
    std::vector<NodeState> state;          // by node
    std::vector<std::uint32_t> first_node; // by definition
    std::vector<HierEdge> edges;
    std::uint32_t reached_nodes = 0; // the nodes before it are on instance paths from the root
    std::uint32_t root_node = kNoNode;
    std::vector<std::uint32_t> post; // the nodes in finish order
    CycleLog cycles;
    std::vector<Unbound> unbound;
    // By definition: unreached from the root, so checked in a context of
    // its own (top level, or inside its text parents)
    std::vector<bool> alone;
    std::size_t context_cells = 0;
    std::size_t bind_steps = 0; // lookups in long contexts
    std::size_t budget = 0;
    bool too_large = false; // over the budget: the search stopped

    explicit Searched(const Database& db)
        : defs(db), scoped(db.defs.size()), first_node(db.defs.size(), kNoNode),
          alone(db.defs.size()) {}

    std::size_t used() const {
        return nodes.size() + edges.size() + context_cells + bind_steps;
    }
};

// For the budget of `search`: 4 entries for each definition and X line,
// and kBaseBudget more
constexpr std::size_t kDefaultBudget = 0;

void search(const Database& db, std::size_t budget, Searched& found);

// Finds the nodes of `found` that reach another node of their definition:
// marks them `cyclic` and reports a cycle for each.
void find_reentries(Searched& found);

} // namespace spice::query::old
