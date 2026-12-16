// The search of the graph of nodes (definition, context): the contexts,
// the bindings of the X lines, the order in which the search finishes the
// nodes, and the call cycles. `finish` (finish.h) makes the answers and
// the diagnostics from what it found.
//
// HSPICE rejects a deck where a definition is instantiated inside an
// instance of itself, also when the inner instance binds its X lines to
// other definitions, so that the expansion would end. Such a path can go
// through two nodes of one definition, so besides the cycles of nodes,
// the search looks for a node that reaches another node of its definition
// (reentry.cc).
//
// The search has a budget: the nodes, the edges, the entries of the
// contexts and the lookups in long contexts that it may use. Only nested
// definitions used in very many combinations along the instance paths go
// over it; the search then stops, and the answers say so.
#pragma once

#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>

#include "query/hier/tables.h"
#include "query/model.h"

namespace spice::query {

// The most call cycles reported, each once
constexpr std::size_t kMaxCycles = 20;
// The most steps read from the search stack to report cycles (a cycle
// found again through another X line costs its length too)
constexpr std::size_t kMaxCycleSteps = 1000000;

// Where the search is with one node
struct NodeState {
    enum class Visit : std::uint8_t { New, OnStack, Done };

    std::uint32_t context = 0;   // the id of its context
    std::uint32_t stack_pos = 0; // its place on the search stack, while it is on it
    Visit visit = Visit::New;
    // It is the first node of a cycle of nodes, or it reaches another
    // node of its definition
    bool cyclic = false;
};

// One step of a call cycle: the X line `elem` of the definition `def`
struct CycleStep {
    DefId def;
    std::uint32_t elem = 0;
};

// One reported call cycle: its steps, from a node of the first definition
// to a node of the same definition
struct CycleReport {
    std::vector<CycleStep> steps;
    // The first node: the cycle is on an instance path from the root when
    // the root reaches this node
    std::uint32_t first = kNoNode;
};

// The reported call cycles, each once by its set of definitions
class CycleLog {
  public:
    std::vector<CycleReport> cycles;
    // There can be more cycles: more than kMaxCycles were found, or more
    // than kMaxCycleSteps steps were read
    bool more = false;

    // Counts `steps` more steps read to report a cycle. False when no
    // more cycle can be reported.
    bool may_report(std::size_t steps);
    // Reports the cycle `steps` from the node `first`, unless a cycle
    // through the same definitions is reported.
    void report(std::vector<CycleStep> steps, std::uint32_t first);

  private:
    std::set<std::vector<DefId>> def_sets_; // of the reported cycles
    std::size_t steps_ = 0;                 // read so far
};

// An X line of a node with no visible definition
struct Unbound {
    std::uint32_t node = 0;
    std::uint32_t elem = 0; // the X line, in the elements of the definition of the node
};

// What the search found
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
    std::vector<std::uint32_t> post; // the nodes in the order the search finished them
    CycleLog cycles;
    std::vector<Unbound> unbound;
    // By definition: no instance path from the root reaches it, and it
    // was checked in a context of its own, as if instantiated at the top
    // level (a nested one: inside its text parents)
    std::vector<bool> alone;
    std::size_t context_cells = 0; // the entries of the contexts
    std::size_t bind_steps = 0;    // the lookups of the binds in long contexts
    std::size_t budget = 0;
    bool too_large = false; // the search went over the budget, and stopped

    explicit Searched(const Database& db)
        : defs(db), scoped(db.defs.size()), first_node(db.defs.size(), kNoNode),
          alone(db.defs.size()) {}

    // What counts toward the budget
    std::size_t used() const {
        return nodes.size() + edges.size() + context_cells + bind_steps;
    }
};

// For the budget of `search`: 4 entries for each definition and X line,
// and kBaseBudget more
constexpr std::size_t kDefaultBudget = 0;

// Searches the hierarchy of `db` with the budget `budget`
void search(const Database& db, std::size_t budget, Searched& found);

// Finds the nodes of `found` that reach another node of their definition:
// marks them `cyclic` and reports a cycle for each.
void find_reentries(Searched& found);

} // namespace spice::query
