// The messages of the evaluator.
#include <string>

#include "eval/limits.h"
#include "spice/eval.h"

namespace spice {

std::string EvalError::message() const {
    switch (kind) {
    case Kind::Undefined:
        return "undefined parameter `" + name + "`";
    case Kind::UnknownFunction:
        return "unknown function `" + name + "`";
    case Kind::Arguments:
        return "`" + name + "` takes " + detail + " argument(s), but " + std::to_string(found) +
               " were given";
    case Kind::Syntax:
        return detail + " in `" + name + "`";
    case Kind::Recursive:
        return "parameter `" + name + "` depends on itself";
    case Kind::NotStatic:
        return "`" + name + "` is only known during a simulation";
    case Kind::NotFinite:
        return "`" + name + "` is not a finite number";
    case Kind::TooManyCalls:
        return "too many different calls of functions (more than " + std::to_string(kMaxCalls) +
               "), the last one of `" + name + "`";
    }
    return {};
}

std::string FarRead::message() const {
    return "`" + name + "` is defined " + std::to_string(levels) +
           " levels above a line that reads it. HSPICE reads at most " +
           std::to_string(kHspiceReadReach) +
           " levels above: it stops, or it takes a nearer value with no message. So HSPICE can "
           "use a different value here";
}

EvalResult EvalResult::of(double value) {
    EvalResult result;
    result.ok = true;
    result.value = value;
    return result;
}

EvalResult EvalResult::failed(EvalError error) {
    EvalResult result;
    result.error = std::move(error);
    return result;
}

} // namespace spice
