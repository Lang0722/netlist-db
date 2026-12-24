// The messages of the evaluator.
#include <string>

#include "eval/limits.h"
#include "spice/eval.h"

namespace spice {

namespace {

std::string fault_text(Value::Fault fault) {
    switch (fault) {
    case Value::Fault::None:
        break;
    case Value::Fault::Braces:
        return "`{` or `}`";
    case Value::Fault::DollarInQuotes:
        return "a `$` inside quotes";
    case Value::Fault::LineInQuotes:
        return "a line inside quotes that is not a `+` line";
    case Value::Fault::CommentInParens:
        return "a `*` comment line inside parentheses";
    case Value::Fault::TextAfter:
        return "text after it that does not read";
    }
    return "a fault";
}

} // namespace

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
        return "the calls of functions take more than " + std::to_string(found) +
               " steps, the last one at `" + name + "`";
    case Kind::TooDeep:
        return "calls of the function `" + name + "` nest more than " +
               std::to_string(kMaxCallDepth) + " deep";
    case Kind::OverrideSelf:
        return "the `X`-line value of `" + name + "` reads `" + name +
               "`, which no level above the new instance defines";
    case Kind::Statistical:
        return "`" + name +
               "` cannot be called directly in an element value or a model card: it belongs "
               "in a `.param`";
    case Kind::Fault:
        return "the value has " + fault_text(fault) + ", which HSPICE rejects";
    case Kind::FunctionOrder:
        return "the instances that evaluate this text, in the order HSPICE creates them, find "
               "a `.param` function `" +
               name + "` and then none: HSPICE rejects the deck";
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

std::string StatisticalCall::message() const {
    const std::string_view file_text = origin.file->text;
    const bool is_function = origin.kind == Origin::Kind::Function;
    std::string out = is_function ? "the function `" : "the parameter `";
    out.append(text_of(file_text, origin.key)).append("` = `");
    out.append(text_of(file_text, origin.value)).append("` calls `").append(function);
    return out + "` in an expression, and HSPICE rejects the deck (\"cannot be defined in "
                 "expressions directly\"): such a function must be the whole value of a "
                 "parameter, with no quotes. The value here is the nominal one";
}

EvalResult EvalResult::failed(EvalError error) {
    EvalResult result;
    result.error = std::move(error);
    return result;
}

} // namespace spice
