// The caveats of the X lines of a path whose `m` expression is zero or less.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "query/old/params/resolver.h"

namespace spice::query::old {

// For the X lines of the levels 1 to `upto`: HSPICE rejects the deck (golden
// `m_expr_zero`). `m` is evaluated in the scope of the line, not of the new
// instance (golden `ovr_scope_more_local`). A number `m` is checked by
// `path_caveats`.
std::vector<std::string> path_m_caveats(Resolver& resolver, std::size_t upto);

} // namespace spice::query::old
