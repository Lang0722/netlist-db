// The definitions whose netlist is an included DSPF (`Flattened`), which
// the load records (dspf/included/attach.h): such a file flattens the
// levels below the definition into names joined by its divider. flat.h
// reads a path through those levels.
#pragma once

#include <string>
#include <string_view>

#include "query/ids.h"
#include "query/lazy.h"
#include "query/name_set.h"

namespace spice::query {

// model.h, which keeps the flattened definitions, includes this file.
struct Database;

// One definition whose netlist is an included DSPF
class Flattened {
  public:
    // The definition `def` whose netlist is the DSPF `file` (as the deck
    // names it), with its `*|DIVIDER` and the prefixes of the names of
    // its parasitic lines
    Flattened(DefId def, std::string file, std::string divider, NameSet parasitic_prefixes);

    DefId def;
    std::string file;
    std::string divider;

    // Whether a name of the definition starts with `prefix` (which ends
    // with the divider): it is a level that the file flattens.
    bool has_prefix(const Database& db, std::string_view prefix) const;

  private:
    // The prefixes that end at a divider of the names of the definition:
    // those of its parasitic lines, from the read of the file, and those
    // of its nodes and elements, collected on the first question
    NameSet parasitic_prefixes_;
    Lazy<NameSet> model_prefixes_;
};

// Adds to `out` the prefixes of `name` that end at `divider`, also those
// of the name without its first letter (the device-letter form of an
// instance section, `mxb0/xi0/mn1` for the levels `xb0/xi0/`).
void add_prefixes(std::string_view name, std::string_view divider, NameSet& out);

// The included DSPF that flattens the definition `def`; null when there
// is none
const Flattened* flattened(const Database& db, DefId def);

} // namespace spice::query
