// Element lines: R, C, L, V, I, M, Q, D, X, E, F, G, H and K, and the
// lines of other letters.
#pragma once

#include <string_view>

#include "failure.h"
#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

// Reads the whole element line at `c` (name first) into `scope`, leaving `c`
// at the next statement. A line not in the form of its element fails
// (NodeCount, NoModel, ...) with `scope` unchanged.
bool read_element_line(Cursor& c, Scope& scope, Failure& failure);

// An E, F, G or H line in a form not read yet (`E1 out 0 LAPLACE ...`), with
// the form's `keyword` and its place
bool is_unsupported_controlled_form(const Cursor& c, std::string_view& keyword, Pos& pos);

} // namespace spice
