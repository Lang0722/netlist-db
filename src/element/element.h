// Element lines: R, C, L, V, I, M, Q, D, X, E, F, G, H and K, and the
// lines of other letters.
#pragma once

#include "failure.h"
#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

// Reads the whole element line at `c` (name first) into `scope`, leaving `c`
// at the next statement. A line not in the form of its element fails
// (NodeCount, NoModel, ...): when its nodes are read, `scope` has it all the
// same, as a record with `has_error`.
bool read_element_line(Cursor& c, Scope& scope, Failure& failure);

// A line with one word, which HSPICE ignores with a warning (decks `element_alone*` and
// `word_alone_*` of scripts/hspice_kit/choices): a name, or a `)` or `"`. `c` is then at the
// next statement.
bool read_lone_word(Cursor& c, Span& word);

} // namespace spice
