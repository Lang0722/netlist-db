// The nets of one level as a DSPF names them: the nodes that its element
// lines and ports name, joined by its `.connect` statements.
#pragma once

#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "netlist/connect.h"
#include "spice/netlist.h"

namespace spice::dspf {

// The nodes of an element line as written. A MOSFET has the four words after
// its name: the words after them can be its model name (models/mos_line.h).
void element_nodes(const ElementLine& line, std::vector<std::string_view>& out);

class LevelNets {
  public:
    // `def`: the definition of the level (null: the top level), for its
    // ports; `active`: the active branches of `level`
    LevelNets(const SubcktDef* def, const Level& level, const std::vector<const Level*>& active);

    const ConnectJoins& joins() const { return joins_; }
    // A port, or a node of an element line, also through `.connect`
    bool has(std::string_view node) const;

  private:
    ConnectJoins joins_;
    std::unordered_set<std::string> keys_; // `node_key` of the net of each node
};

} // namespace spice::dspf
