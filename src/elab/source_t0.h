// The DC value of a V, I or P line that has none: the value of its transient function
// at t=0, which HSPICE's `.op` uses (docs/HSPICE.md: `src_forms`, `src_fn_nodc`,
// `src_sin_t0`, `src_delay_scale`).
//   PULSE, PU, EXP, SFFM   the first argument
//   SIN, COS           offset + amplitude * sin(phase) or cos(phase), the phase
//                      (sixth argument) in degrees; a delay does not change it
//   PWL, PL, PWLZ      the value at t = -TD (`TD=` among the arguments, else
//                      on the line, else 0): the first value before the
//                      first point, linear between two points, the later
//                      value at a repeated time, the last after the end. A
//                      `z` of a PWLZ is the value before it, 0 at the first point
//   AM                 0 (`sa*(oc + sin(...))*sin(...)` at t=0, or before a delay)
#pragma once

#include <cstddef>
#include <functional>

#include "spice/eval.h"
#include "spice/netlist.h"

namespace spice {

struct SourceT0 {
    enum class Status {
        Value,           // `value`
        Failed,          // an argument has no value: `error`
        TooFewArguments, // the function lacks the argument it needs
        NoPoint,         // a PWL with no point
        Unknown,         // a function with no rule here (`pat`)
    };
    Status status = Status::Unknown;
    double value = 0;
    EvalError error;
};

// The argument `k` of the function of `line`, a V, I or P line
ValueRef source_argument(const ElementLine& line, std::size_t k);

// Whether that argument is the `z` of a PWLZ, which is no value
bool is_no_connection(const ElementLine& line, std::size_t k);

// For `line`, a V, I or P line with a transient function; `eval` computes a
// value of the line at its level.
SourceT0 source_value_at_t0(const ElementLine& line,
                            const std::function<EvalResult(ValueRef)>& eval);

} // namespace spice
