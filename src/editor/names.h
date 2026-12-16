// The names of a document: what each level defines (subckts, models,
// parameters, functions, ports), and what each word of an element line and
// of a value was read as (the sites of spice/editor.h).
//
// The levels follow the text: a `.subckt` body is a level inside its holder,
// an included file is read into the level of its include line, and the
// statements after an `.alter` line are a level of their own.
#pragma once

#include "editor/document.h"
#include "spice/tree.h"

namespace spice::editor {

// `document` already has the files of `deck`.
void read_names(const Deck& deck, Document& document);

} // namespace spice::editor
