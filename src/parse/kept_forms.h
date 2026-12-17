// The forms that the parser reads as written but HSPICE rejects or warns
// about: a `.param` function with no arguments, a PWL with an odd number of
// values, a PWL repeat time that is not before its last time point.
#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

#include "spice/diagnostic.h"
#include "spice/tree.h"

namespace spice {

// The diagnostics of the records `scope.order[first]` and after (the
// records of one statement), with `at` set and no `pos`.
void kept_form_diagnostics(std::string_view file_text, const Scope& scope, std::size_t first,
                           std::vector<Diagnostic>& out);

} // namespace spice
