// The nodes that the lines of a level name, and the one rule for what net a
// name is there. Rules measured on HSPICE: golden/NOTES.md, "Nodes and nets"
// (decks of scripts/hspice_kit/net_rules and scripts/hspice_kit/connect).
//
// A name is first renamed to the node that its `.connect` net keeps
// (netlist/connect.h). The kept name then says what the net is, by the first
// of these that applies:
//   1. a port of the instance: the node that the X line gives to the port.
//      This holds for a name of ground too: in an instance with a port named
//      `gnd` or `0`, every name of ground is that node (`nr_port_gnd`);
//   2. a name of ground: the ground;
//   3. a `.global` name of the top level: one net at every level;
//   4. else a node of the level.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "netlist/connect.h"
#include "spice/netlist.h"

namespace spice {

// Appends the nodes of an element line as written, in pin order: R, C, L, V,
// I `1 2`; M the four words after its name (the words after them can be its
// model name: models/instance_nodes.h); Q `c b e [s]`; D `p n`; X its nodes; E, F,
// G, H the two nodes, then the controlling nodes; K none; another element the
// nodes the parser found. A Q or D line with an error can have more.
void line_nodes(const ElementLine& line, std::vector<std::string_view>& out);

// As the `.subckt` line writes them; none for the top level (null)
std::vector<std::string_view> port_names(const SubcktDef* def);

// The `.global` names of the top level, ground excluded
struct GlobalNets {
    // By `node_key`: the key of the net. A name that a top-level `.connect`
    // joins to another `.global` name, or to ground, is that net at every
    // level (`nr_top_two_globals`, `nr_top_ground_global`). When the net of
    // the top level keeps another name, the `.global` net stays apart from it
    // (`nr_top_local_global`).
    std::unordered_map<std::string, std::string> net_of;
    // The name of each net but ground, as first written
    std::vector<std::string_view> names;
};

// Those of `levels`: the top level and its branches that are read. `joins`:
// the joins of the top level.
GlobalNets global_nets(const std::vector<const Level*>& levels, const ConnectJoins& joins);

enum class NetKind : std::uint8_t { Port, Ground, Global, Local };

// What the net `key` (ConnectJoins::net_of) of a level is. `has_port`: a port
// of the instance is on it (false where a walk starts: no X line gives its
// ports a node).
NetKind net_kind(const std::string& key, bool has_port, const GlobalNets& globals);

// One net at every level, by its name
inline bool is_shared(NetKind kind) { return kind == NetKind::Ground || kind == NetKind::Global; }

} // namespace spice
