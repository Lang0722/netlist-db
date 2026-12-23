// The `m` of an element or `X` line that is a number of zero or less. HSPICE
// rejects such a line on an instance path ("Multiplication factor(M) ...
// cannot be < or = zero", golden `elem_m_zero`, `hier_m_zero`) and runs a
// deck where no instance path reaches it (`elem_m_zero_unused`).
#pragma once

#include <string>

#include "spice/netlist.h"

namespace spice::query {

// True when the last `m=` of `line` is a number of zero or less, also in quotes
// and with a sign; `written` gets it as written. An expression is not computed
// here: the elaboration checks the value of each `m` (src/elab/elaborator.cc).
bool m_not_positive(const ElementLine& line, std::string& written);

// The last `m=` of an X line, when it is an expression and not a number
// (also in quotes, with a sign); null otherwise.
const KeyValue* m_expression(const ElementLine& line);

} // namespace spice::query
