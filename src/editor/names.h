// The names of a document: what each level defines (subckts, models,
// parameters, functions, ports), and what each word of an element line and
// of a value was read as (the sites of editor/tables.h).
//
// The levels are those of the Netlists: the top level of a top file, a
// `.subckt` body inside its holder, an `.if` branch inside its level, and an
// `.alter` run inside the run before it. An included file is read into the
// level of its include line.
#pragma once

#include "editor/document.h"
#include "spice/netlist.h"
#include "spice/tree.h"

namespace spice::editor {

// `document` already has the files of `deck`; `netlists[k]` is the Netlist of
// top file `k`.
void read_names(const Deck& deck, const std::vector<const Netlist*>& netlists,
                Document& document);

} // namespace spice::editor
