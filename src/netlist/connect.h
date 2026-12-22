// The nodes that the `.connect` statements of one level join, and the
// problems of the statements. Rules measured on HSPICE: golden/NOTES.md,
// "Nodes and nets" (decks of scripts/hspice_kit/connect).
//   - The statements are applied in order, and the nodes they join are one
//     net. A net keeps the first node of its first statement: two new nodes
//     make a net named by the first (`connect_basic`), a new node joins the
//     net of the other (`connect_chain`, `connect_chain_rev`), and two nets
//     keep the name of the older one (`connect2_two_groups`).
//   - A net that holds ground is ground (`connect_ground_first`). When it
//     keeps another name, HSPICE replaces ground and rejects the deck
//     (`connect_ground_second`, `connect3_ground_joins_group`).
//   - A statement that names a node that no element line and no port of the
//     level uses is ignored (`connect_unused_node`, `connect2_unused_first`,
//     `connect3_through_unused`). Ground is always used.
//   - Two names of one node join nothing (`connect_same_node`, `connect_case`).
//     Two ports joined make HSPICE reject the definition (`connect_two_ports`).
//     A name with a `.` names a node of another level, which the manual
//     forbids (`connect_hier_name`): it is read as a node of this level.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "spice/netlist.h"

namespace spice {

// The key of a node name: `0` for a name of the ground, else the name in
// lower case (HSPICE reads node names in any letter case)
std::string node_key(std::string_view node);
void node_key(std::string_view node, std::string& key); // into a buffer

struct ConnectProblem {
    enum class Kind : std::uint8_t {
        SameNode,       // the two names are one node: nothing is joined
        TwoPorts,       // two ports of the level: joined, and HSPICE rejects the deck
        Hierarchical,   // a name with a `.`
        Unused,         // a name that the level does not use: the statement is ignored
        GroundReplaced, // ground joins a net that keeps another name: HSPICE rejects the deck
    };
    Kind kind = Kind::SameNode;
    std::size_t statement = 0; // an index in the statements given
    // Hierarchical, Unused: the first such name of the statement.
    // GroundReplaced: the name that the net keeps.
    std::string_view node;
};

// What the `.connect` statements of one level do
struct ConnectJoins {
    // By the key of a node (`node_key`), for each node joined to another
    // one: the name of the node that its net keeps, as its first statement
    // writes it, or `0` for a net that holds ground
    std::unordered_map<std::string, std::string_view> joined;
    // A statement gets the first of SameNode, TwoPorts, Hierarchical and
    // Unused that applies, then GroundReplaced; in the order of the statements
    std::vector<ConnectProblem> problems;

    // The node that `node` is joined to, or `node`
    std::string_view node_of(std::string_view node) const;
    // The key of the net of `node` at the level: that of the node it is joined to
    std::string net_of(std::string_view node) const { return node_key(node_of(node)); }
};

// The joins of `statements` (those of a level and of its active branches,
// in netlist order), at a level with the ports `ports` whose element lines
// (X lines too) use the nodes `used`
ConnectJoins join_nodes(const std::vector<const Item<Connect>*>& statements,
                        const std::vector<std::string_view>& ports,
                        const std::vector<std::string_view>& used);

} // namespace spice
