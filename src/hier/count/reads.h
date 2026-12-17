// What the contents of a subckt read: the parameters that the key of an
// instance of it holds in the memo, and the subckts that its X lines find
// above the instance, found without evaluating anything.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "hier/count/memo.h"
#include "models/selector.h"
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
    // `selector` and `lists` (of the levels with models) must outlive the
    // finder. `values`: the names that the values of the element lines read
    // count too.
    ReadFinder(const Level& top, ParHier parhier, Selector& selector, Lists& lists, bool values);

    // For an instance of `def` under the end of `path`, whose lines see the
    // models of `list`. Null when not known: its contents call a `.param
    // f(x)` function, a bin of an instance above has limits that read
    // parameters, an `.if` branch defines models or subckts, or a subckt
    // instantiates itself. Two instances get the same Reads when the lines
    // in and under them see the same models and find the same subckts.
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
    // A subckt name, as a key, that a line looks up above the instance, and
    // the definition it finds there (null: none)
    using Lookup = std::pair<std::string, const SubcktDef*>;
    // The reads of `def` for the lines that make `lookups` (each name once)
    struct Found {
        std::vector<Lookup> lookups;
        std::unique_ptr<Reads> reads; // null: not known
    };

    // Null for a subckt being read (it instantiates itself) or too deep a
    // hierarchy. Valid until the next call.
    const Found* found(const SubcktDef& def, const Definitions& on_path, ListNumber list);
    std::unique_ptr<Reads> find_reads(const SubcktDef& def, const Definitions& on_path,
                                      ListNumber list, std::vector<Lookup>& lookups);
    bool lines_read(const Level& level, const Definitions& inner, ListNumber inner_list,
                    NameList& all, std::vector<Lookup>& lookups);
    void add_lookup(const Definitions& inner, const std::string& key, const SubcktDef* def,
                    std::vector<Lookup>& lookups) const;
    bool mosfet_reads(const ElementLine& line, const Definitions& inner, NameList& all);
    const Names* names(ValueRef value);
    const Names* text_names(std::string_view text);
    const Names* limit_names(const Item<Model>& model);

    ParHier parhier_;
    Selector& selector_;
    Lists& lists_;
    bool values_ = false;
    // The `.param f(x)` functions anywhere in the netlist.
    std::unordered_set<std::string> functions_;
    // The subckt names, as keys, that a definition below the top level
    // defines: only these find another definition from another place.
    std::unordered_set<std::string> scoped_;
    // By definition, then by list of the levels with models.
    std::unordered_map<const SubcktDef*, std::unordered_map<ListNumber, std::vector<Found>>>
        found_;
    std::vector<const SubcktDef*> reading_;
    // The parameters that an expression (by text) and the limits of a bin
    // read; null when not known.
    std::unordered_map<std::string_view, std::unique_ptr<Names>> names_;
    std::unordered_map<const Item<Model>*, std::unique_ptr<Names>> limit_names_;
    const Names no_names_; // those of a number
};

} // namespace spice
