// The names of a document: what each level defines (subckts, models,
// parameters, functions, ports), and what each word of an element line
// and of a value was read as (the sites of spice/editor.h).
//
// The levels follow the text: a `.subckt` body is a level inside the
// level that holds it, an included file is read into the level of its
// include line, and the statements after an `.alter` line are a level of
// their own. This is where a reader finds a definition; which definition
// HSPICE uses for an instance is a question for the query engine.
#pragma once

#include "editor/document.h"
#include "spice/tree.h"

namespace spice::editor {

// Fills the levels, the definitions, the functions, the globals and the
// tables of each file of `document` from `deck`, whose files it has.
void read_names(const Deck& deck, Document& document);

} // namespace spice::editor
