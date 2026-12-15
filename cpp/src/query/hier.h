// The hierarchy of a loaded deck: which definition each X line binds to
// along the instance paths, and how many instances the expanded design
// has (it is never expanded). The load computes it once (hier/analyze.h),
// and the queries read it.
//
// HSPICE finds the definition of an X line along the instance path: for
// an X line in the definition of the instance P, it looks in the
// definitions written inside P's definition, then in those of the
// definition of P's parent instance, and so on up the path, then at the
// top level. So one X line can bind to different definitions on different
// paths.
//
// The analysis therefore counts over a graph of nodes (definition,
// context), where the context is what the lookups of the X lines depend
// on: the definitions above on the instance path that nest a definition
// whose name some X line calls. A deck with no such nested definition has
// one node for each definition.
//
// The nodes that the root reaches come first. A definition that no
// instance path from the root reaches is checked too, as if it were
// instantiated at the top level: its nodes are "imagined", and have 0
// copies.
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

// The part of the budget of a search of the hierarchy that does not grow
// with the deck: the analysis may use 4 entries for each definition and X
// line and this many more.
constexpr std::size_t kBaseBudget = 4000000;

// The number of instances of a definition in the expanded hierarchy, or
// why there is no number
struct Copies {
    enum class Kind : std::uint8_t {
        Count,
        // A call cycle is at or above it: a definition is instantiated
        // inside an instance of itself, and HSPICE rejects the deck
        Cycle,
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

// The copies of two sets of instances together
Copies sum(Copies a, Copies b);

// A node (definition, context)
struct HierNode {
    DefId def;
    // Its edges in `Hier::edges`: one for each X line of the first run of
    // `def`, in the order of the lines. So the edges of two nodes of one
    // definition are side by side.
    Range32 edges;
    std::uint32_t next = kNoNode; // the next node of the same definition
    Copies copies;
};

// One X line of a node
struct HierEdge {
    std::uint32_t target = kNoNode; // the node that it instantiates
    std::uint32_t elem = 0;         // the X line, in the elements of the definition of the node
};

// What the analysis found about one definition
struct DefHier {
    std::uint32_t first_node = kNoNode; // kNoNode: not analysed (not active)
    // The number of X lines that bind to it, on some instance path from
    // the root or in a definition that the root does not reach
    std::uint32_t x_lines = 0;
    // The number of its element lines of the first run that are not X
    // lines
    std::uint32_t devices = 0;
    Copies copies; // of all its nodes together
    // It nests a definition whose name some X line calls: the lookups
    // below it depend on it
    bool scoped = false;
    // An X line in it or below it can call a name that such a definition
    // nests. The other definitions bind every X line at the top level,
    // on every path, and have one node.
    bool hot = false;
};

// A total of the expanded hierarchy for one type of element
// (`resistor`, `mosfet`, ...)
struct TypeTotal {
    std::string type;
    std::uint64_t count = 0;
};

struct Hier {
    std::vector<HierNode> nodes;
    std::vector<HierEdge> edges;
    // The nodes before this one are on instance paths from the root; the
    // others are imagined.
    std::uint32_t reached_nodes = 0;
    std::vector<DefHier> defs; // by DefId

    // The totals of the expanded hierarchy, when `has_expanded`: the
    // devices by type (sorted by type), the subckt instances, and the
    // parasitic R and C of included DSPF files. `expanded_note` says why
    // there are none, or what they leave out (empty: nothing to say).
    bool has_expanded = false;
    std::vector<TypeTotal> expanded_devices;
    std::vector<TypeTotal> expanded_parasitics;
    std::uint64_t expanded_instances = 0;
    std::string expanded_note;

    // The names of more than one element line of the first run of an
    // active definition (diagnostic `duplicate_element`), sorted
    std::vector<std::pair<DefId, Sym>> dup_elements;
    // The analysis stopped: too many lookup contexts. The nodes then have
    // no edges.
    bool too_large = false;
    // The lookups of the binds in long contexts (they count toward the
    // budget of the analysis)
    std::size_t bind_steps = 0;

    // Whether an instance path from the root reaches `def`
    bool reached(DefId def) const;

    // The nodes whose bindings the answers use for a definition: its
    // nodes on instance paths when the root reaches it, else all its
    // nodes. To read them:
    //     for (n = first_node(def); n != kNoNode; n = next_binding_node(n))
    std::uint32_t first_node(DefId def) const { return defs[def.index].first_node; }
    std::uint32_t next_binding_node(std::uint32_t node) const;
    // Whether the node `node` is one of the binding nodes of its
    // definition
    bool binding_node(std::uint32_t node) const;
    // The number of binding nodes of `def`
    std::size_t binding_nodes(DefId def) const;

    // Whether more than one element line of `def` is named `name`
    bool dup_element(DefId def, Sym name) const;
    // The number of names of `def` that more than one element line has
    std::size_t dup_element_names(DefId def) const;
};

} // namespace spice::query
