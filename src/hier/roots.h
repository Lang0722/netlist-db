// The definitions of a netlist by name: where a walk or a path can start.
// A nested definition has a qualified name, its text parents and itself
// joined by `>` (`outer>cell`); a name can hold `>` itself (`bus<1>`).
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "spice/netlist.h"

namespace spice {

// The definitions of the first run, each before those written inside it:
// of a level, its own first, then those of its `.if` branches.
std::vector<const SubcktDef*> all_definitions(const Netlist& netlist);

// `outer>cell`, as the `.subckt` lines write the names
std::string qualified_name(const SubcktDef& def);

struct FoundDefinition {
    enum class Result { Found, Ambiguous, NotFound };
    Result result = Result::NotFound;
    const SubcktDef* def = nullptr; // Found
    // Ambiguous: the qualified names of the nested definitions of the name,
    // in the order of `all_definitions`. NotFound: the closest qualified
    // names, the closest first (text/close_names.h, by plain name when the
    // name has no `>`, else by qualified name).
    std::vector<std::string> names;
};

// In any letter case, without white space around it: the top-level
// definition of `name`, else the one nested definition of that name; else,
// for a name with `>`, the qualified name read from the top level: the whole
// rest as a name, else each split at a `>` from the left, the first that
// names a definition. A definition in an `.if` branch is named as one of its
// level: of a name that a level defines itself and in a branch, or in two
// branches, its own, else the first written.
FoundDefinition find_definition(const Netlist& netlist, std::string_view name);

} // namespace spice
