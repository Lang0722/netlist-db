// What a cell needs to be a netlist of its own: the cells that it uses, those that these use, and so on. And what such a netlist
// cannot have: what nothing defines, and what only the text of a cell around it defines.
#pragma once

#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "navigator.h"
#include "spice/netlist.h"

namespace view {

class CellNeeds {
  public:
    explicit CellNeeds(const Navigator& of);

    void add(const spice::SubcktDef& cell); // and all that it uses
    bool has(const spice::Subckt& cell) const { return cells_.count(&cell) != 0; }
    void add_card(std::string_view model); // one that a simulator can read, and the parser cannot

    // The cells and models that are used and that nothing defines, by their names. `modules`: those in Verilog-A, in small letters
    std::set<std::string> missing(const std::unordered_set<std::string>& modules) const;
    // What this instance uses and only the text of a cell around it defines: `the model nch, which is defined inside the cell amp`.
    // `path`: the levels that lead to it; `text`: the lines of all cells that are needed
    std::string from_around(const Place& at, const spice::InstancePath& path, const std::string& text) const;

  private:
    void add_level(const spice::Level& level);

    const Navigator& of_;
    std::vector<const spice::Level*> tops_; // the top level, and the branches of its `.if` blocks
    std::unordered_set<const spice::Subckt*> cells_, inner_; // those that are needed, and those that are defined in one of them
    std::unordered_set<std::string> cards_; // the models that have one, in small letters
};

} // namespace view
