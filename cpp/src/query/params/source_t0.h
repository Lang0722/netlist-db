// The value at t=0 of the function of a V or I line with no DC value
// (golden `src_fn_nodc`, `src_sin_t0`, `pwl_*`).
#pragma once

#include <cstddef>

#include "query/params/resolver.h"

namespace spice::query {

// The value at t=0 of the function `function` of a source line at the
// level `level`; `td` is the `TD=` parameter of the line, or null. The
// nodes and the caveats of its words go to the frame in progress.
//
// PULSE, EXP and SFFM give their first argument (the value before the
// waveform starts), SIN gives offset + amplitude * sin(phase), PWL its
// value at t=0 with its delay, AM gives 0. The other functions have no
// value here.
Outcome source_t0(Resolver& resolver, const ParamDef& function, const ParamDef* td,
                  std::size_t level);

} // namespace spice::query
