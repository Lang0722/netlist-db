// What the contents of a subckt read: the parameters that the key of an
// instance of it holds in the memo, found without evaluating anything.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "models/selector.h"
#include "models/usage/memo.h"
#include "spice/eval.h"
#include "spice/netlist.h"

namespace spice {

// The parameters, in lower case, that the contents of a subckt (its lines
// and the instances under it) read.
struct Reads {
    // Read from the level of the instance or above: the values passed on
    // its line that matter.
    std::unordered_set<std::string> all;
    // Read from above the level of the instance, in a fixed order.
    std::vector<std::string> outside;
    // A condition compares exactly, so a parameter can have another value
    // there than in an expression.
    bool in_conditions = false;
};

class ReadFinder {
  public:
    // `selector` and `lists` must outlive the finder.
    ReadFinder(const Level& top, ParHier parhier, Selector& selector, Lists& lists);

    // For an instance of `def` under the end of `path`, whose lines see
    // `list`. Null when not known: its contents call a `.param f(x)`
    // function, a bin of an instance above has limits that read parameters,
    // an `.if` branch defines models or subckts, or a subckt instantiates
    // itself.
    const Reads* reads_on_path(const SubcktDef& def, const InstancePath& path, ListNumber list);

  private:
    using Names = std::vector<std::string>;
    // Each name once, in the order added.
    struct NameList {
        Names order;
        std::unordered_set<std::string> seen;
        bool in_conditions = false; // a condition read one of them
        void add(const Names& names);
    };
    using Definitions = std::vector<const Level*>;

    const Reads* reads(const SubcktDef& def, const Definitions& on_path, ListNumber list);
    std::unique_ptr<Reads> find_reads(const SubcktDef& def, const Definitions& on_path,
                                      ListNumber list);
    bool lines_read(const Level& level, const Definitions& inner, ListNumber inner_list,
                    NameList& all);
    bool mosfet_reads(const ElementLine& line, const Definitions& inner, NameList& all);
    const Names* names(ValueRef value);
    const Names* text_names(std::string_view text);
    const Names* limit_names(const Item<Model>& model);

    ParHier parhier_;
    Selector& selector_;
    Lists& lists_;
    // The `.param f(x)` functions anywhere in the netlist.
    std::unordered_set<std::string> functions_;
    // By definition, then by list of definitions; null when not known.
    std::unordered_map<const SubcktDef*, std::unordered_map<ListNumber, std::unique_ptr<Reads>>>
        found_;
    std::vector<const SubcktDef*> reading_;
    // The parameters that an expression (by text) and the limits of a bin
    // read; null when not known.
    std::unordered_map<std::string_view, std::unique_ptr<Names>> names_;
    std::unordered_map<const Item<Model>*, std::unique_ptr<Names>> limit_names_;
    const Names no_names_; // those of a number
};

} // namespace spice
