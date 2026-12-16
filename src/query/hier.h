// The hierarchy of a loaded deck: which definition each X line binds to along
// the instance paths, and how many instances the (never expanded) design has.
// Computed once at load (hier/analyze.h).
//
// HSPICE looks up an X line along the instance path (golden/NOTES.md,
// "Subcircuit definitions and the `X` lookup"), so one X line can bind to
// different definitions on different paths. The analysis therefore counts over
// nodes (definition, context), where the context is the definitions above on
// the path that nest a name some X line calls; a deck with no such nesting has
// one node per definition. Nodes the root reaches come first; a definition the
// root does not reach is checked as if instantiated at the top level
// ("imagined" nodes, 0 copies).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "query/ids.h"

namespace spice::query {

// "No node": an X line with no visible definition, or the end of a list
constexpr std::uint32_t kNoNode = UINT32_MAX;

// The analysis may use 4 entries per definition and X line plus this many.
constexpr std::size_t kBaseBudget = 4000000;

// The number of instances of a definition in the expanded hierarchy, or why
// there is no number
struct Copies {
    enum class Kind : std::uint8_t {
        Count,
        Cycle,    // a call cycle at or above it: HSPICE rejects the deck
        Overflow, // more than 2^64
        NoRoot,   // a deck of definitions alone, loaded with no `top`
        Inactive, // a second definition of a name, or one inside it: not used
        TooLarge, // the analysis stopped (too many lookup contexts)
    };
    Kind kind = Kind::Count;
    std::uint64_t count = 0; // Count

    static Copies of(std::uint64_t count) { return Copies{Kind::Count, count}; }
    static Copies none(Kind why) { return Copies{why, 0}; }

    bool has_count() const { return kind == Kind::Count; }
};

Copies sum(Copies a, Copies b);

// A node (definition, context)
struct HierNode {
    DefId def;
    // In `Hier::edges`: one per X line of the first run of `def`, in line
    // order, so the edges of two nodes of one definition line up.
    Range32 edges;
    std::uint32_t next = kNoNode; // the next node of the same definition
    Copies copies;
};

// One X line of a node
struct HierEdge {
    std::uint32_t target = kNoNode;
    std::uint32_t elem = 0;         // the X line, in the elements of the definition of the node
};

struct DefHier {
    std::uint32_t first_node = kNoNode; // kNoNode: not analysed (not active)
    // X lines that bind to it, on some path from the root or in a definition
    // the root does not reach
    std::uint32_t x_lines = 0;
    std::uint32_t devices = 0; // element lines of the first run that are not X lines
    Copies copies; // of all its nodes together
    // It nests a definition whose name some X line calls.
    bool scoped = false;
    // An X line in it or below can call a name that a scoped definition
    // nests. Other definitions bind every X line at the top level and have
    // one node.
    bool hot = false;
};

struct TypeTotal {
    std::string type; // `resistor`, `mosfet`, ...
    std::uint64_t count = 0;
};

struct Hier {
    std::vector<HierNode> nodes;
    std::vector<HierEdge> edges;
    // Nodes before this one are on paths from the root; the others are imagined.
    std::uint32_t reached_nodes = 0;
    std::vector<DefHier> defs; // by DefId

    // The totals of the expanded hierarchy, when `has_expanded` (devices
    // sorted by type; parasitics of included DSPF files). `expanded_note`
    // says why there are none, or what they leave out.
    bool has_expanded = false;
    std::vector<TypeTotal> expanded_devices;
    std::vector<TypeTotal> expanded_parasitics;
    std::uint64_t expanded_instances = 0;
    std::string expanded_note;

    // Names of more than one element line of the first run of an active
    // definition (diagnostic `duplicate_element`), sorted
    std::vector<std::pair<DefId, Sym>> dup_elements;
    // Too many lookup contexts: the analysis stopped and nodes have no edges.
    bool too_large = false;
    // Bind lookups in long contexts (they count toward the budget)
    std::size_t bind_steps = 0;

    bool reached(DefId def) const;

    // The nodes whose bindings the answers use: those on paths from the root
    // when the root reaches `def`, else all its nodes. To read them:
    //     for (n = first_node(def); n != kNoNode; n = next_binding_node(n))
    std::uint32_t first_node(DefId def) const { return defs[def.index].first_node; }
    std::uint32_t next_binding_node(std::uint32_t node) const;
    bool binding_node(std::uint32_t node) const;
    std::size_t binding_nodes(DefId def) const;

    bool dup_element(DefId def, Sym name) const;
    // The number of names of `def` that more than one element line has
    std::size_t dup_element_names(DefId def) const;
};

} // namespace spice::query
