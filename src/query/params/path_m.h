// The caveats of the X lines of a path whose `m` is an expression with a
// value of zero or less, for the queries of the resolution of parameters.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "query/params/resolver.h"

namespace spice::query {

// The caveats of the X lines that make the levels 1 to `upto` and whose
// `m` is an expression with a value of zero or less: HSPICE rejects the
// deck (golden `m_expr_zero`). `m` is evaluated in the scope of the line,
// not in the new instance (golden `ovr_scope_more_local`). A number as
// written is checked by `path_caveats`.
std::vector<std::string> path_m_caveats(Resolver& resolver, std::size_t upto);

} // namespace spice::query
