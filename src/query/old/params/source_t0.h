// The value at t=0 of the function of a V or I line with no DC value
// (golden `src_fn_nodc`, `src_sin_t0`, `pwl_*`).
#pragma once

#include <cstddef>

#include "query/old/params/resolver.h"

namespace spice::query::old {

// `td`: the `TD=` of the line, or null. What the words read goes to the
// frame on top. PULSE, EXP and SFFM give their first argument, SIN offset +
// amplitude * sin(phase), PWL its value at t=0 after its delay, AM 0; other
// functions have no value.
Outcome source_t0(Resolver& resolver, const ParamDef& function, const ParamDef* td,
                  std::size_t level);

} // namespace spice::query::old
