// What a cell needs to be a netlist of its own: the cells that it uses, those that these use, and
// so on. And what such a netlist cannot have: what nothing defines, and what only the text of a
// cell around it defines.
#pragma once

#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "spice/netlist.h"
#include "view/navigator.h"

namespace spice::view {

class CellNeeds {
  public:
    explicit CellNeeds(const Navigator& of);

    void add(const SubcktDef& cell); // and all that it uses
    bool has(const Subckt& cell) const { return cells_.count(&cell) != 0; }
    void add_card(std::string_view model); // one that a simulator can read, and the parser cannot

    // The cells and models that are used and that nothing defines, by their names. `modules`: those
    // in Verilog-A, in small letters
    std::set<std::string> missing(const std::unordered_set<std::string>& modules) const;
    // What this instance uses and only the text of a cell around it defines: `the model nch, which
    // is defined inside the cell amp`. `path`: the levels that lead to it
    std::string from_around(const Place& at, const InstancePath& path) const;

  private:
    void add_level(const Level& level);

    const Navigator& of_;
    std::vector<const Level*> tops_; // the top level, and the branches of its `.if` blocks
    // those that are needed, and those that are defined in one of them
    std::unordered_set<const Subckt*> cells_, inner_;
    std::unordered_set<std::string> cards_; // the models that have one, in small letters
};

} // namespace spice::view
