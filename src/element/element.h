// Element lines: R, C, L, V, I, M, Q, D, X, E, F, G, H and K, and the
// lines of other letters.
#pragma once

#include <string_view>

#include "failure.h"
#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

// Reads the element line at `c` (its name first) and adds the element to
// `scope`. The line must be used as a whole: on success, `c` is at the
// next statement. A line that does not have the form of its element gives
// an error in plain words (NodeCount, NoModel, ...), and `scope` is not
// changed.
bool read_element_line(Cursor& c, Scope& scope, Failure& failure);

// Whether the line at `c` is an E, F, G or H line in a form that is not
// read yet (`E1 out 0 LAPLACE ...`). `keyword` is the keyword of the form,
// and `pos` its place.
bool is_unsupported_controlled_form(const Cursor& c, std::string_view& keyword, Pos& pos);

} // namespace spice
