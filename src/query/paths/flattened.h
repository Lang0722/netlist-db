// The definitions whose netlist is an included DSPF, which flattens the
// levels below into names joined by its divider (recorded by
// dspf/included/attach.h).
#pragma once

#include <string>
#include <string_view>

#include "query/ids.h"
#include "query/lazy.h"
#include "query/name_set.h"

namespace spice::query {

// (model.h includes this file)
struct Database;

class Flattened {
  public:
    // `file` as the deck names it; `divider`: its `*|DIVIDER`
    Flattened(DefId def, std::string file, std::string divider, NameSet parasitic_prefixes);

    DefId def;
    std::string file;
    std::string divider;

    // `prefix` ends with the divider: true for a level the file flattens
    bool has_prefix(const Database& db, std::string_view prefix) const;

  private:
    // The name prefixes that end at a divider: of the parasitic lines (from
    // the read of the file), and of the nodes and elements (on first use)
    NameSet parasitic_prefixes_;
    Lazy<NameSet> model_prefixes_;
};

// The prefixes that end at `divider`, also those without the first letter
// (the device-letter form: `mxb0/xi0/mn1` for the levels `xb0/xi0/`)
void add_prefixes(std::string_view name, std::string_view divider, NameSet& out);

// Null when there is none
const Flattened* flattened(const Database& db, DefId def);

} // namespace spice::query
