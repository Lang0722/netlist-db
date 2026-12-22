// The nets of one instance, by the rule of netlist/level_nets.h: the nodes of
// its lines and ports, joined by its `.connect` statements. A net is named by
// its key: `0` for a name of ground, else the `node_key` of the node that its
// `.connect` net keeps.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "models/instance_nodes.h"
#include "spice/netlist.h"

namespace spice {

// A node of an element line
struct LinePin {
    std::uint32_t element = 0; // in `InstanceNets::elements`
    std::uint32_t pin = 0;     // its place among the nodes of the line, from 0
};

class InstanceNets {
  public:
    // `path`: the levels from the top level to the instance, their models
    // entered (Selector::enter); `def`: its definition (null: the top level);
    // `start`: the walk starts at the instance, so its ports are nodes of its
    // own; `more_used`: as for `instance_joins`. `path`, `selector` and
    // `globals` must outlive this.
    InstanceNets(const InstancePath& path, const SubcktDef* def, bool start,
                 const Selector& selector, const GlobalNets& globals,
                 const std::vector<std::string_view>& more_used = {});

    const SubcktDef* def() const { return def_; }
    // Its element lines and those of its active branches, in netlist order
    const std::vector<const ElementLine*>& elements() const { return elements_; }
    // As the `.subckt` line writes them; none at the top level
    const std::vector<std::string_view>& ports() const { return ports_; }
    const ConnectJoins& joins() const { return joins_; }
    const GlobalNets& globals() const { return globals_; }

    // As `instance_nodes`
    void nodes(const ElementLine& line, std::vector<std::string_view>& out) const;

    std::string net_of(std::string_view node) const;
    // The net of the node that a `.connect` net keeps, by its `node_key`. Not
    // the same key for a `.global` name that the top level joins to another
    // one (GlobalNets::net_of).
    const std::string& shared_net(const std::string& key) const;
    NetKind kind(const std::string& net) const;
    // The ports on `net`, in port order
    std::vector<std::size_t> ports_on(const std::string& net) const;
    // The pins on the nets `nets`, in line order
    std::vector<LinePin> pins_on(const std::vector<std::string>& nets) const;

  private:
    bool has_port(const std::string& net) const;

    const InstancePath& path_;
    const SubcktDef* def_;
    bool start_;
    const Selector& selector_;
    const GlobalNets& globals_;
    std::vector<const ElementLine*> elements_;
    std::vector<std::string_view> ports_;
    ConnectJoins joins_;
};

} // namespace spice
