// The faults that HSPICE rejects inside the text of a value (Value::Fault):
// found in the values of a statement once it is read, and kept on each value.
#pragma once

#include <cstddef>
#include <string_view>

#include "spice/tree.h"

namespace spice {

// The fault of the text of a value. `quoted`: all of `text` is inside quotes.
Value::Fault value_fault(std::string_view text, bool quoted);

// Sets the fault of each value of the records `scope.order[first]` and after
// (the records of one statement)
void mark_value_faults(std::string_view file_text, Scope& scope, std::size_t first);

} // namespace spice
