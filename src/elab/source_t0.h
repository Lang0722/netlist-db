// The DC value of a V or I line that has none: the value of its transient
// function at t=0, which HSPICE's `.op` uses (golden/NOTES.md: `src_forms`,
// `src_fn_nodc`, `src_sin_t0`, `src_delay_scale`).
//   PULSE, EXP, SFFM   the first argument
//   SIN                offset + amplitude * sin(phase), the phase (sixth
//                      argument) in degrees; a delay does not change it
//   PWL                the value at t = -TD (`TD=` among the arguments, else
//                      on the line, else 0): the first value before the
//                      first point, linear between two points, the later
//                      value at a repeated time, the last after the end
//   AM                 0 (`sa*(oc + sin(...))*sin(...)` at t=0, or before a delay)
#pragma once

#include <cstddef>
#include <functional>
#include <string_view>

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

// The argument `k` of the function of `line`, a V or I line
ValueRef source_argument(const ElementLine& line, std::size_t k);

// For `line`, a V or I line with a transient function; `eval` computes a
// value of the line at its level.
SourceT0 source_value_at_t0(const ElementLine& line,
                            const std::function<EvalResult(ValueRef)>& eval);

} // namespace spice
