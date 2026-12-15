// The functions that an expression can call with no `.param` function of
// that name.
#pragma once

#include <string_view>

namespace spice::query {

// Whether `name` (in any letter case) is a built-in function. A `.param`
// function of that name hides it where it is visible.
bool is_builtin(std::string_view name);

} // namespace spice::query
