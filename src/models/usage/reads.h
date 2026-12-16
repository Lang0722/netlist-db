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

// The parameters that the contents of a subckt read (its own lines, and
// those of the instances under it), in lower case
struct Reads {
    // Every parameter that a level of an instance of it reads from the
    // level of the instance or above: the values passed on its line that
    // matter
    std::unordered_set<std::string> all;
    // Those read from above the level of the instance, in a fixed order
    std::vector<std::string> outside;
    // Whether the condition of an `.if` line is among the readers. A
    // condition compares exactly: a parameter can have another value there
    // than in an expression.
    bool in_conditions = false;
};

// Finds and keeps what the contents of each definition read
class ReadFinder {
  public:
    // For the netlist under `top`, whose parameters follow `parhier`.
    // `selector` gives the models of a definition and `lists` the numbers
    // of the lists of definitions: both must live as long as the finder.
    ReadFinder(const Level& top, ParHier parhier, Selector& selector, Lists& lists);

    // What the contents of `def` read, for an instance of it under the
    // level at the end of `path`, whose lines see the list `list`. Null
    // when that is not known: its contents call a function defined with
    // `.param f(x)=...`, a bin of an instance above has limits that read
    // parameters, a branch of an `.if` block defines models or subckts,
    // or a subckt instantiates itself.
    const Reads* reads_on_path(const SubcktDef& def, const InstancePath& path, ListNumber list);

  private:
    using Names = std::vector<std::string>;
    // Names in the order they were added, each once
    struct NameList {
        Names order;
        std::unordered_set<std::string> seen;
        bool in_conditions = false; // whether a condition read one of them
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
    // The functions defined with `.param f(x)=...` anywhere in the netlist
    std::unordered_set<std::string> functions_;
    // What the contents of a definition read, under each list of
    // definitions (null: not known)
    std::unordered_map<const SubcktDef*, std::unordered_map<ListNumber, std::unique_ptr<Reads>>>
        found_;
    // The definitions whose reads are being found
    std::vector<const SubcktDef*> reading_;
    // The parameters that an expression reads, by its text, and those that
    // the limits of a bin read (null: not known)
    std::unordered_map<std::string_view, std::unique_ptr<Names>> names_;
    std::unordered_map<const Item<Model>*, std::unique_ptr<Names>> limit_names_;
};

} // namespace spice
