#include "query/old/params/reasons.h"

#include "query/old/params/format.h"
#include "query/old/show.h"
#include "text/number_text.h"

namespace spice::query::old::reasons {

using std::string;
using std::string_view;

const char* const kTooDeep =
    "parameter references are nested too deeply (more than 256 levels, or very "
    "large expressions): not resolved";

const char* const kTooMuch =
    "the value needs more than 100000 evaluations (functions called with very "
    "many different arguments, or very many names): not resolved";

const char* const kTooLarge =
    "the walks of the hierarchy in this call read more than 4000000 `X` lines";

const char* const kNotAnalysed =
    "the hierarchy was not analysed (diagnostic `hierarchy_too_large`)";

const char* const kOutOfRange =
    "the value is out of the range of a 64-bit float (an overflow): not resolved";

const char* const kBraces =
    "HSPICE P-2019.06 reads `{` and `}` as `[` and `]` and rejects the deck "
    "(golden `param_braces`, `brace_quoted_param`): no value";

const char* const kDollar =
    "the text has a `$` inside quotes: HSPICE P-2019.06 does not read it as the "
    "start of a comment there, and it rejects the deck (golden "
    "`rcl_quoted_dollar`: \"Undefined parameter or function definition\"; "
    "`rcl_quoted_dollar_line`: \"Illegal character in statement\"): no value";

const char* const kCommentLine =
    "the text has a line that HSPICE P-2019.06 does not join to it, and it "
    "rejects the deck: a line inside quotes that is not a `+` line, which is a "
    "`*` or `$` comment line, a blank line or a line with only spaces (golden "
    "`quoted_cmtline`, `quoted_dollarline_elem`, `quoted_blank_line`, "
    "`quoted_spaces_elem`: \"string misses dexter quotation mark\"), or a `*` "
    "comment line inside open parentheses with no quotes (golden "
    "`paren_cmtline_call`: \"Illegal character in statement\"): no value";

const char* const kNoValue = "no value";

const char* const kTemperDefault = "HSPICE's default: the first run has no `.temp` line";

const char* const kTemperDefaultStep = "25 (no `.temp` line in the first run: HSPICE's default)";

const char* const kTempUsesTemper = "the `.temp` value uses `temper`: no value";

const char* const kUsesTemperUnresolved = "uses `temper`, whose value is not resolved";

string undefined(const Database& db, string_view name) {
    if (db.has_protected) {
        return ticked(name) +
               " is not defined on this path, or a `.prot` region defines it: the loader "
               "does not read `.prot` regions (diagnostic `protected_region`), and HSPICE "
               "uses the definitions inside them (golden `prot_param`)";
    }
    return ticked(name) +
           " is not defined on this path: HSPICE rejects a deck with an expression that "
           "names a parameter not defined where the expression is evaluated (golden "
           "`pe_scope_global`: \"Undefined parameter or function definition\")";
}

string not_visible(string_view name) {
    return string("no `.param` function ") + ticked(name) +
           " is visible where this text is evaluated: HSPICE rejects this deck or reads "
           "the name as an output variable (golden `func_body_undef_global`: "
           "\"Undefined function definition\"; `func_nested_global`: `h(...)` is read "
           "as an output variable)";
}

string statistical_direct(string_view function) {
    return string("HSPICE rejects `") + string(function) +
           "()` directly in an element expression or a `.model` card (golden "
           "`stat_direct`, `stat_in_mos`, card kit deck `c_stat_direct`: \"cannot be "
           "defined in expressions directly\"): it belongs in a `.param`";
}

string override_self(string_view name) {
    return string("the `X`-line override of ") + ticked(name) + " uses " + ticked(name) +
           " itself, which HSPICE looks up above the new instance, and no scope above "
           "it defines " +
           ticked(name) +
           ": HSPICE rejects the deck (golden `ovr_self_global`: \"cannot redefine "
           "parameter to itself\")";
}

string cycle(const std::vector<string>& names) {
    return string("cycle: ") + join(names, " -> ") + " (each value needs the next one)";
}

string calls_itself(string_view name) {
    return string("the function ") + ticked(name) + " calls itself";
}

string number_out_of_range(string_view text) {
    return string("the number ") + ticked(text) + " is out of range";
}

string unreadable(string_view text, string_view error) {
    return string("cannot read the expression ") + ticked(text) + ": " + string(error);
}

string arity(string_view name, std::size_t takes, std::size_t got) {
    return ticked(name) + " takes " + std::to_string(takes) + " arguments, not " +
           std::to_string(got);
}

string sticky_top(string_view name, string_view near_path, string_view what, string_view first) {
    return string("under parhier=local the nearest ") + ticked(name) + " is the one of " +
           ticked(near_path) + ", but " + ticked(first) + ", an instance " + string(what) +
           " that HSPICE creates before this one (breadth-first), evaluates the same "
           "text, finds no " +
           ticked(name) + " above it and uses the top-level " + ticked(name) +
           "; HSPICE then keeps the top-level " + ticked(name) +
           " for this text in the later instances (golden `func_scope_local`, "
           "`func_sticky_local`, `func_sticky_ovr_local`)";
}

string sticky_unchecked(string_view name, string_view near_path, string_view what,
                        string_view why) {
    return string("under parhier=local HSPICE uses the top-level ") + ticked(name) +
           " instead of the one of " + ticked(near_path) + " when an instance " + string(what) +
           " that it creates before this one evaluates the same text and finds no " + ticked(name) +
           " above it (golden `func_scope_local`, `func_sticky_local`, "
           "`func_sticky_ovr_local`); this was not checked: " +
           string(why);
}

string shadow_unchecked(string_view name, string_view what, FuncKind kind, string_view why) {
    const string used = kind == FuncKind::Param ? string("the `.param` function ") + ticked(name)
                                                : string("the built-in ") + ticked(name);
    return ticked(name) +
           " is also a built-in function: HSPICE keeps the kind of function (`.param` "
           "or built-in) that the instance " +
           string(what) +
           " that it creates first uses for this text (golden `func_shadow_scope`, "
           "`func_shadow_more`, `func_shadow_more_local`); this answer uses " +
           used + ", and the order was not checked: " + string(why);
}

string shadow_order_unchecked(string_view name, string_view what, string_view why) {
    return ticked(name) +
           " is also a built-in function: HSPICE keeps the kind of function (`.param` "
           "or built-in) that the instance " +
           string(what) +
           " that it creates first uses for this text (golden `func_shadow_scope`, "
           "`func_shadow_more`, `func_shadow_more_local`); the order was not checked: " +
           string(why);
}

string shadow_later_rejects(string_view name, string_view what, string_view later) {
    return string("HSPICE rejects this deck: the instances ") + string(what) +
           " that HSPICE creates up to this one use a `.param` function " + ticked(name) +
           " for this text, and HSPICE keeps that kind of function for the later "
           "instances, but " +
           ticked(later) + ", created after this one, finds no `.param` function " + ticked(name) +
           " above it (golden `func_shadow_scope`, `func_shadow_more`, "
           "`func_shadow_more_local`: \"Undefined parameter or function definition\" "
           "for the later instance); this answer is for this instance, which uses the "
           "`.param` function";
}

string shadow_later_unchecked(string_view name, string_view what, string_view why) {
    return ticked(name) +
           " is also a built-in function: HSPICE rejects the deck when an instance " +
           string(what) + " that it creates after this one finds no `.param` function " +
           ticked(name) +
           " above it (golden `func_shadow_scope`, `func_shadow_more`, "
           "`func_shadow_more_local`); this was not checked: " +
           string(why);
}

string shadow_first_builtin(string_view name, string_view near_path, string_view what,
                            string_view first) {
    return ticked(name) + " is a built-in function, and the `.param` function " + ticked(name) +
           " of " + ticked(near_path) + " is visible here, but " + ticked(first) +
           ", an instance " + string(what) +
           " that HSPICE creates first (breadth-first), evaluates the same text, finds "
           "no `.param` function " +
           ticked(name) +
           " above it and uses the built-in; HSPICE then keeps the built-in for this "
           "text in the later instances (golden `func_shadow_scope`: x2.xk.rk)";
}

string shadow_rejects(string_view name, string_view what, string_view first, string_view none) {
    return string("HSPICE rejects this deck: ") + ticked(first) + ", an instance " + string(what) +
           " that HSPICE creates first (breadth-first), uses a `.param` function " + ticked(name) +
           " for this text, and HSPICE keeps that kind of function for the later "
           "instances, but " +
           ticked(none) + ", created after it and before this one, finds no `.param` function " +
           ticked(name) +
           " above it (golden `func_shadow_scope`, `func_shadow_more`, "
           "`func_shadow_more_local`: \"Undefined parameter or function definition\")";
}

string shadow_none_here(string_view name, string_view what, string_view first) {
    return string("no `.param` function ") + ticked(name) + " is visible here, and " +
           ticked(first) + ", an instance " + string(what) +
           " that HSPICE creates before this one (breadth-first), uses a `.param` "
           "function " +
           ticked(name) +
           " for this text: HSPICE keeps that kind of function for the later instances "
           "and rejects this deck, though " +
           ticked(name) +
           " is also a built-in function (golden `func_shadow_scope`, "
           "`func_shadow_more`, `func_shadow_more_local`: \"Undefined parameter or "
           "function definition\")";
}

string param_altered(string_view name, std::uint32_t alter, string_view at) {
    return ticked(name) + " is changed by .alter #" + std::to_string(alter) + " at " + string(at) +
           ": this is the first run's value (golden `alter`: the changes of the "
           "`.alter` blocks accumulate over the runs)";
}

string func_altered(string_view name, std::uint32_t alter, string_view at) {
    return string("the function ") + ticked(name) + " is defined again by .alter #" +
           std::to_string(alter) + " at " + string(at) + ": this is the first run's value";
}

string statistical_nominal(string_view function) {
    return ticked(function) +
           " gives its nominal value, as HSPICE's `.op` without Monte Carlo does "
           "(golden `stat_nominal`)";
}

string reset_to_zero(string_view function, double argument) {
    return string("`") + string(function) + "(" + short_number(argument) +
           ")` is out of its range (-1 to 1): HSPICE reads 0 and gives a warning (deck "
           "`eng_" +
           string(function) + "_range` of `scripts/hspice_kit/engines`: \"Reset value of " +
           string(function) + "(...) to zero\")";
}

string reads_zero(string_view name) {
    return ticked(name) + " reads 0: in a value HSPICE gives it the value at the `.op` point";
}

string override_shadowed(string_view what, string_view name, string_view text, string_view at,
                         string_view used, string_view path) {
    return "HSPICE does not use this override: under parhier=global " + string(what) + " `" +
           string(name) + "=" + string(text) + "` at " + string(at) + " wins over it, so " +
           string(used) + " (golden `parhier_global`, `nested_global`; resolve_param on " +
           ticked(path) + " gives the chain)";
}

string shadow_used(string_view name, bool has_value, double value, string_view why) {
    if (has_value) return "the instance uses " + string(name) + " = " + short_number(value);
    return "the instance's " + ticked(name) + " has no value (" + string(why) + ")";
}

string m_not_positive(string_view path, string_view text, double value) {
    return ticked(path) + " has `m=" + string(text) + "` = " + plain_text(value) +
           ": HSPICE rejects a multiplier of zero or less on an instance path (golden "
           "`m_expr_zero`, `hier_m_zero`)";
}

string source_t0(string_view function) {
    return "the line has no DC value: HSPICE's `.op` uses the value of its " + string(function) +
           " at t=0 (golden `src_fn_nodc`, `src_sin_t0`, `src_delay_scale`)";
}

string uses_temper(double value, string_view source) {
    return string("uses `temper` = ") + plain_text(value) + " (" + string(source) +
           "; golden `temper`, `temper_default`)";
}

string temper_from_temp(string_view at) {
    return string("the first `.temp` value, at ") + string(at);
}

string temper_from_tnom(string_view at) {
    return string("the first run has no `.temp` line, so HSPICE uses `.option tnom`, at ") +
           string(at);
}

string more_temperatures(string_view at) {
    return string("the deck sets more than one temperature (`.temp` at ") + string(at) +
           "): HSPICE runs each one; this value uses the first";
}

} // namespace spice::query::old::reasons
