// The texts of the reasons and caveats of values.
#include "query/reasons.h"

#include "eval/limits.h"
#include "query/show.h"
#include "scan/values.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

constexpr std::size_t kTextMax = 120;

// At most kTextMax characters, then `…`
string cut(string_view text) {
    std::size_t characters = 0;
    for (std::size_t at = 0; at < text.size(); ++at) {
        if (continues_character(text[at])) continue;
        if (characters == kTextMax) return string(text.substr(0, at)) + "…";
        ++characters;
    }
    return string(text);
}

// `param_braces`, `brace_quoted_param`, `rcl_quoted_dollar*`, `quoted_*`, `paren_cmtline_call`,
// `ut3_x_space`
string fault_reason(Value::Fault fault) {
    switch (fault) {
    case Value::Fault::None: break;
    case Value::Fault::Braces:
        return "HSPICE P-2019.06 reads `{` and `}` as `[` and `]` and rejects the deck: no "
               "value";
    case Value::Fault::DollarInQuotes:
        return "the text has a `$` inside quotes: HSPICE P-2019.06 does not read it as the start "
               "of a comment there, and it rejects the deck (\"Undefined parameter or function "
               "definition\", or \"Illegal character in statement\"): no value";
    case Value::Fault::LineInQuotes:
    case Value::Fault::CommentInParens:
        return "the text has a line that HSPICE P-2019.06 does not join to it, and it rejects the "
               "deck: a line inside quotes that is not a `+` line, which is a `*` or `$` comment "
               "line, a blank line or a line with only spaces (\"string misses dexter quotation "
               "mark\"), or a `*` comment line inside open parentheses with no quotes (\"Illegal "
               "character in statement\"): no value";
    case Value::Fault::TextAfter:
        return "the text after it does not read, so it can be a part of a longer value, and HSPICE "
               "P-2019.06 rejects the deck: no value";
    }
    return "the text has a fault that HSPICE rejects: no value";
}

} // namespace

// `func_shadow_scope`, `func_shadow_more`, `func_shadow_more_local`, `func_sticky_local`
string creation_order(const InstanceOrder::Decision& decision) {
    const string& name = decision.name;
    if (decision.after) {
        return "HSPICE rejects this deck: the instances that HSPICE creates up to this one find "
               "a `.param` function " + ticked(name) + " for this text, and HSPICE keeps that "
               "kind of function for the later instances, but " + ticked(decision.first) +
               ", created after this one, finds none (\"Undefined parameter or function "
               "definition\" for the later instance); this answer is for this instance, which "
               "uses the `.param` function";
    }
    if (decision.earlier == EarlierCalls::Unknown) {
        return "the search of the order in which HSPICE creates the instances read more than " +
               std::to_string(kMaxOrderLines) + " `X` lines: the call of " + ticked(name) +
               " takes the nearest definition, which an earlier instance can change";
    }
    return ticked(decision.first) +
           ", an instance that HSPICE creates before this one (breadth-first), evaluates the "
           "same text and finds no `.param` function " + ticked(name) +
           " below the top level: HSPICE keeps its choice (the top-level function or the "
           "built-in) for the text in the later instances; this answer follows that order";
}

// `pe_scope_global`, `func_body_undef_global`, `func_nested_global`, `rcl_output_var`,
// `ovr_self_global`, `stat_direct`, `stat_in_mos`, `c_stat_direct`, `func_shadow_*`
string why_no_value(const EvalError& error, bool has_encrypted) {
    using Kind = EvalError::Kind;
    const string name = ticked(error.name);
    switch (error.kind) {
    case Kind::Undefined:
        if (has_encrypted) {
            return name + " is not defined on this path, or an encrypted block (`.prot "
                          "freelib`), which is not read, defines it (diagnostic "
                          "`encrypted_block`)";
        }
        return name + " is not defined on this path: HSPICE rejects a deck with an expression "
                      "that names a parameter not defined where the expression is evaluated "
                      "(\"Undefined parameter or function definition\")";
    case Kind::UnknownFunction:
        return "no `.param` function " + name +
               " is visible where this text is evaluated: HSPICE rejects this deck or reads "
               "the name as an output variable, as `h(...)` (\"Undefined function definition\")";
    case Kind::Arguments:
        return name + " takes " + error.detail + " arguments, not " + std::to_string(error.found);
    case Kind::Syntax:
        return "cannot read the expression " + ticked(cut(error.name)) + ": " + error.detail;
    case Kind::Recursive: {
        const string loop =
            error.detail.empty() ? error.name + " -> " + error.name : error.detail;
        return "cycle: " + loop + " (each value needs the next one)";
    }
    case Kind::NotStatic:
        return name + " is an output variable, known only during a simulation: no value";
    case Kind::NotFinite:
        if (!error.detail.empty()) return error.detail + " is not a finite number";
        return "the value of " + ticked(cut(error.name)) +
               " is out of the range of a 64-bit float (an overflow): not resolved";
    case Kind::TooManyCalls:
        return "the value needs more than " + std::to_string(error.found) +
               " different calls of functions (functions called with very many different "
               "arguments): not resolved";
    case Kind::TooDeep:
        return "the calls of the function " + name + " nest more than " +
               std::to_string(kMaxCallDepth) + " deep: the function calls itself";
    case Kind::OverrideSelf:
        return "the `X`-line override of " + name + " uses " + name +
               " itself, which HSPICE looks up above the new instance, and no scope above it "
               "defines " +
               name +
               ": HSPICE rejects the deck (\"cannot redefine parameter to itself\")";
    case Kind::Statistical:
        return "HSPICE rejects `" + error.name +
               "()` directly in an element expression or a `.model` card (\"cannot be defined "
               "in expressions directly\"): it belongs in a `.param`";
    case Kind::Fault: return fault_reason(error.fault);
    case Kind::FunctionOrder:
        return "HSPICE rejects this deck: the instances that evaluate this text, in the order "
               "HSPICE creates them (breadth-first), first use a `.param` function " +
               name + ", and a later one finds none (\"Undefined parameter or function "
                      "definition\")";
    }
    return error.message();
}

// `opt_three`, `stat_nominal`
string nominal_value_of(string_view function) {
    return ticked(function) +
           (is_optimized(function)
                ? " gives its start value, as in HSPICE without an optimization"
                : " gives its nominal value, as HSPICE's `.op` without Monte Carlo does");
}

// `eng_asin_range`, `eng_acos_range`
string reset_to_zero(string_view function, double argument) {
    const string f(function);
    return "`" + f + "(" + short_number(argument) +
           ")` is out of its range (-1 to 1): HSPICE reads 0 and gives a warning (\"Reset value "
           "of " + f + "(...) to zero\")";
}

string reads_zero(string_view name) {
    return ticked(name) + " reads 0: in a value HSPICE gives it the value at the `.op` point";
}

string uses_temper(double value, string_view source) {
    return "uses `temper` = " + plain_text(value) + " (" + string(source) + ")";
}

} // namespace spice::query
