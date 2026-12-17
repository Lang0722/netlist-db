// The nets of one instance as the elaboration makes them (elaborator.cc):
//   - every ground name is the one ground net (golden `ground_alias`);
//   - a `.global` name of the top level is one net at every level
//     (`global_net`), but in an instance whose port has the name, where the
//     port is the node of the X line;
//   - the `.connect` statements of the level join its nodes (netlist/connect.h);
//     at the level where the walk starts, a net that holds a `.global` name
//     is that `.global` net.
// A net is named by its key: `0` for ground, else the `node_key` of the node
// that its `.connect` net keeps.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "models/selector.h"
#include "netlist/connect.h"
#include "spice/levels.h"
#include "spice/netlist.h"

namespace spice {

// The `node_key` of each `.global` name of the top level and of its active
// branches, ground excluded
std::unordered_set<std::string> global_keys(const Level& top, const ActiveBranches& active);

// A node of an element line
struct LinePin {
    std::uint32_t element = 0; // in `InstanceNets::elements`
    std::uint32_t pin = 0;     // its place among the nodes of the line, from 0
};

// The nodes of `line` as written, in pin order (InstanceNets::nodes); for a
// MOSFET, every word that can be a node: those before its model name, and
// the word read as its model name
void written_nodes(const ElementLine& line, std::vector<std::string_view>& out);

class InstanceNets {
  public:
    // `path`: the levels from the top level to the instance, their models
    // entered (Selector::enter); `def`: its definition (null: the top level);
    // `start`: the walk starts at the instance, so its ports are nodes of its
    // own; `more_used`: nodes that lines other than its element lines name
    // (the records of a DSPF), which `.connect` can join. `path`, `selector`
    // and `globals` must outlive this.
    InstanceNets(const InstancePath& path, const SubcktDef* def, bool start,
                 const Selector& selector, const std::unordered_set<std::string>& globals,
                 const std::vector<std::string_view>& more_used = {});

    const SubcktDef* def() const { return def_; }
    // Its element lines and those of its active branches, in netlist order
    const std::vector<const ElementLine*>& elements() const { return elements_; }
    // As the `.subckt` line writes them; none at the top level
    const std::vector<std::string_view>& ports() const { return ports_; }
    const ConnectJoins& joins() const { return joins_; }

    // The nodes of `line` as written, in pin order: R, C, L, V, I `1 2`; M the
    // words before its model name; Q `c b e [s]`; D `p n`; X its nodes;
    // E, F, G, H the two nodes, then the controlling nodes; K none; another
    // element the nodes the parser found.
    void nodes(const ElementLine& line, std::vector<std::string_view>& out) const;

    // The net of `node`
    std::string net_of(std::string_view node) const;
    // `net` is a `.global` net here
    bool is_global(const std::string& net) const;
    // The ports on `net`, in port order
    std::vector<std::size_t> ports_on(const std::string& net) const;
    // The pins on the nets `nets`, in line order
    std::vector<LinePin> pins_on(const std::vector<std::string>& nets) const;

  private:
    const InstancePath& path_;
    const SubcktDef* def_;
    bool start_;
    const Selector& selector_;
    const std::unordered_set<std::string>& globals_;
    std::vector<const ElementLine*> elements_;
    std::vector<std::string_view> ports_;
    ConnectJoins joins_;
};

} // namespace spice
