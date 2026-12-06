//! The reasons that a value has none, shared by the resolver and its
//! clients. The wording is part of the answers: tests and
//! `query/tests/selector_agree.rs` classify answers by parts of it.

use super::fmt::fmt_num;
use crate::Netlist;

/// Past [`super::budget::MAX_DEPTH`] (or `MAX_HEIGHT`). The text names the
/// number; a test checks that the two agree.
pub(super) const TOO_DEEP: &str = "parameter references are nested too deeply (more than 256 levels, or very large expressions): not resolved";

/// Past [`super::budget::MAX_EVALS`]. The text names the number; a test
/// checks that the two agree.
pub(super) const TOO_MUCH: &str = "the value needs more than 100000 evaluations (functions called with very many different arguments, or very many names): not resolved";

/// Why a creation-order walk was not done: past
/// [`super::budget::MAX_STICKY`]. The text names the number; a test checks
/// that the two agree.
pub(super) const TOO_LARGE: &str =
    "the walks of the hierarchy in this call read more than 4000000 `X` lines";

/// Why a creation-order walk was not done.
pub(super) const NOT_ANALYSED: &str =
    "the hierarchy was not analysed (diagnostic `hierarchy_too_large`)";

const UNDEFINED: &str = "HSPICE rejects a deck with an expression that names a parameter not defined where the expression is evaluated (golden `pe_scope_global`: \"Undefined parameter or function definition\")";

/// The reason for a name that no scope of the path defines.
pub(super) fn undefined(net: &Netlist, name: &str) -> String {
    if net.protected {
        format!(
            "`{name}` is not defined on this path, or a `.prot` region defines it: the loader does not read `.prot` regions (diagnostic `protected_region`), and HSPICE uses the definitions inside them (golden `prot_param`)"
        )
    } else {
        format!("`{name}` is not defined on this path: {UNDEFINED}")
    }
}

/// The reason of a call of a function that no scope of the call defines.
pub(super) fn not_visible(name: &str) -> String {
    format!(
        "no `.param` function `{name}` is visible where this text is evaluated: HSPICE rejects this deck or reads the name as an output variable (golden `func_body_undef_global`: \"Undefined function definition\"; `func_nested_global`: `h(...)` is read as an output variable)"
    )
}

pub(super) const OUT_OF_RANGE: &str =
    "the value is out of the range of a 64-bit float (an overflow): not resolved";

pub(super) const BRACES: &str = "HSPICE P-2019.06 reads `{` and `}` as `[` and `]` and rejects the deck (golden `param_braces`, `brace_quoted_param`): no value";

/// The reason for a text with a `$` inside quotes (see
/// `crate::lower::one_line`, which keeps it there).
pub(super) const DOLLAR: &str = "the text has a `$` inside quotes: HSPICE P-2019.06 does not read it as the start of a comment there, and it rejects the deck (golden `rcl_quoted_dollar`: \"Undefined parameter or function definition\"; `rcl_quoted_dollar_line`: \"Illegal character in statement\"): no value";

/// The reason for a text with a line that HSPICE does not join to it (see
/// `crate::lower::one_line`, which keeps it on a line of its own): a line
/// inside quotes that is not a `+` line, or a `*` comment line inside open
/// parentheses with no quotes.
pub(super) const COMMENT_LINE: &str = "the text has a line that HSPICE P-2019.06 does not join to it, and it rejects the deck: a line inside quotes that is not a `+` line, which is a `*` or `$` comment line, a blank line or a line with only spaces (golden `quoted_cmtline`, `quoted_dollarline_elem`, `quoted_blank_line`, `quoted_spaces_elem`: \"string misses dexter quotation mark\"), or a `*` comment line inside open parentheses with no quotes (golden `paren_cmtline_call`: \"Illegal character in statement\"): no value";

/// The reason of a statistical function directly in an element expression
/// or a `.model` card.
pub(super) fn statistical_direct(f: &str) -> String {
    format!(
        "HSPICE rejects `{f}()` directly in an element expression or a `.model` card (golden `stat_direct`, `stat_in_mos`, card kit deck `c_stat_direct`: \"cannot be defined in expressions directly\"): it belongs in a `.param`"
    )
}

/// The reason of an `X`-line override of `name` that uses `name` itself
/// where no scope above the new instance defines it.
pub(super) fn override_self(name: &str) -> String {
    format!(
        "the `X`-line override of `{name}` uses `{name}` itself, which HSPICE looks up above the new instance, and no scope above it defines `{name}`: HSPICE rejects the deck (golden `ovr_self_global`: \"cannot redefine parameter to itself\")"
    )
}

/// The reason of each name of a cycle.
pub(super) fn cycle(names: &[&str]) -> String {
    format!(
        "cycle: {} (each value needs the next one)",
        names.join(" -> ")
    )
}

/// The reason of a `.param` function that calls itself.
pub(super) fn calls_itself(shown: &str) -> String {
    format!("the function `{shown}` calls itself")
}

/// The golden cases of the creation-order rule of the function lookup.
const GOLDEN_STICKY: &str =
    "golden `func_scope_local`, `func_sticky_local`, `func_sticky_ovr_local`";

/// The golden cases of a `.param` function with the name of a built-in.
const GOLDEN_SHADOW: &str =
    "golden `func_shadow_scope`, `func_shadow_more`, `func_shadow_more_local`";

/// The kind of function that a lookup uses.
#[derive(Debug, Clone, Copy)]
pub(super) enum FuncKind {
    Param,
    Builtin,
}

/// The note of a call that keeps the top-level `name` by the
/// creation-order rule: `first` (an instance `what`) found no `name` above
/// it, where this instance's nearest one is that of `near_path`.
pub(super) fn sticky_top(name: &str, near_path: &str, what: &str, first: &str) -> String {
    format!(
        "under parhier=local the nearest `{name}` is the one of `{near_path}`, but `{first}`, an instance {what} that HSPICE creates before this one (breadth-first), evaluates the same text, finds no `{name}` above it and uses the top-level `{name}`; HSPICE then keeps the top-level `{name}` for this text in the later instances ({GOLDEN_STICKY})"
    )
}

/// The note of a call whose creation-order rule was not checked, for
/// `why`.
pub(super) fn sticky_unchecked(name: &str, near_path: &str, what: &str, why: &str) -> String {
    format!(
        "under parhier=local HSPICE uses the top-level `{name}` instead of the one of `{near_path}` when an instance {what} that it creates before this one evaluates the same text and finds no `{name}` above it ({GOLDEN_STICKY}); this was not checked: {why}"
    )
}

/// The note of a call of a built-in name whose first instance was not
/// found, for `why`; the answer uses a function of kind `kind`.
pub(super) fn shadow_unchecked(name: &str, what: &str, kind: FuncKind, why: &str) -> String {
    let used = match kind {
        FuncKind::Param => format!("the `.param` function `{name}`"),
        FuncKind::Builtin => format!("the built-in `{name}`"),
    };
    format!(
        "`{name}` is also a built-in function: HSPICE keeps the kind of function (`.param` or built-in) that the instance {what} that it creates first uses for this text ({GOLDEN_SHADOW}); this answer uses {used}, and the order was not checked: {why}"
    )
}

/// The note of a call of a built-in name whose first instance with no
/// `.param` function was not found, for `why`.
pub(super) fn shadow_order_unchecked(name: &str, what: &str, why: &str) -> String {
    format!(
        "`{name}` is also a built-in function: HSPICE keeps the kind of function (`.param` or built-in) that the instance {what} that it creates first uses for this text ({GOLDEN_SHADOW}); the order was not checked: {why}"
    )
}

/// The note of a call that uses a `.param` function where `later`, an
/// instance created after this one, finds none.
pub(super) fn shadow_later_rejects(name: &str, what: &str, later: &str) -> String {
    format!(
        "HSPICE rejects this deck: the instances {what} that HSPICE creates up to this one use a `.param` function `{name}` for this text, and HSPICE keeps that kind of function for the later instances, but `{later}`, created after this one, finds no `.param` function `{name}` above it ({GOLDEN_SHADOW}: \"Undefined parameter or function definition\" for the later instance); this answer is for this instance, which uses the `.param` function"
    )
}

/// The note of a call that uses a `.param` function, where the later
/// instances were not checked, for `why`.
pub(super) fn shadow_later_unchecked(name: &str, what: &str, why: &str) -> String {
    format!(
        "`{name}` is also a built-in function: HSPICE rejects the deck when an instance {what} that it creates after this one finds no `.param` function `{name}` above it ({GOLDEN_SHADOW}); this was not checked: {why}"
    )
}

/// The note of a call that uses the built-in, where the `.param` function
/// of `near_path` is visible, because `first`, created first, used the
/// built-in.
pub(super) fn shadow_first_builtin(name: &str, near_path: &str, what: &str, first: &str) -> String {
    format!(
        "`{name}` is a built-in function, and the `.param` function `{name}` of `{near_path}` is visible here, but `{first}`, an instance {what} that HSPICE creates first (breadth-first), evaluates the same text, finds no `.param` function `{name}` above it and uses the built-in; HSPICE then keeps the built-in for this text in the later instances (golden `func_shadow_scope`: x2.xk.rk)"
    )
}

/// The reason of a call when `first` used a `.param` function and `none`,
/// created after it and before this one, found none.
pub(super) fn shadow_rejects(name: &str, what: &str, first: &str, none: &str) -> String {
    format!(
        "HSPICE rejects this deck: `{first}`, an instance {what} that HSPICE creates first (breadth-first), uses a `.param` function `{name}` for this text, and HSPICE keeps that kind of function for the later instances, but `{none}`, created after it and before this one, finds no `.param` function `{name}` above it ({GOLDEN_SHADOW}: \"Undefined parameter or function definition\")"
    )
}

/// The reason of a call that finds no `.param` function where `first`,
/// created before it, used one.
pub(super) fn shadow_none_here(name: &str, what: &str, first: &str) -> String {
    format!(
        "no `.param` function `{name}` is visible here, and `{first}`, an instance {what} that HSPICE creates before this one (breadth-first), uses a `.param` function `{name}` for this text: HSPICE keeps that kind of function for the later instances and rejects this deck, though `{name}` is also a built-in function ({GOLDEN_SHADOW}: \"Undefined parameter or function definition\")"
    )
}

/// The reason of a parameter with neither a number nor a text.
pub(super) const NO_VALUE: &str = "no value";

/// The reason of a number as written that is not finite.
pub(super) fn number_out_of_range(text: &str) -> String {
    format!("the number `{text}` is out of range")
}

/// The reason of a text that `netlist_expr` cannot parse (`quoted`: the
/// text as `fmt::quote` shows it).
pub(super) fn unreadable(quoted: &str, err: &dyn std::fmt::Display) -> String {
    format!("cannot read the expression `{quoted}`: {err}")
}

/// The reason of a call of `shown` with `got` arguments where it takes
/// `takes`.
pub(super) fn arity(shown: &str, takes: usize, got: usize) -> String {
    format!("`{shown}` takes {takes} arguments, not {got}")
}

/// The caveat of a parameter `name` that `.alter` block `a` at `at`
/// changes.
pub(super) fn param_altered(name: &str, a: u32, at: &str) -> String {
    format!(
        "`{name}` is changed by .alter #{a} at {at}: this is the first run's value (golden `alter`: the changes of the `.alter` blocks accumulate over the runs)"
    )
}

/// The caveat of a function `shown` that `.alter` block `a` at `at`
/// defines again.
pub(super) fn func_altered(shown: &str, a: u32, at: &str) -> String {
    format!(
        "the function `{shown}` is defined again by .alter #{a} at {at}: this is the first run's value"
    )
}

/// The caveat of a statistical function `f` read at its nominal value.
pub(super) fn statistical_nominal(f: &str) -> String {
    format!(
        "`{f}` gives its nominal value, as HSPICE's `.op` without Monte Carlo does (golden `stat_nominal`)"
    )
}

/// The caveat of `asin` or `acos` (`f`) with the argument `x`, out of -1
/// to 1, read as 0.
pub(super) fn reset_to_zero(f: &str, x: f64) -> String {
    format!(
        "`{f}({})` is out of its range (-1 to 1): HSPICE reads 0 and gives a warning (deck `eng_{f}_range` of `scripts/hspice_kit/engines`: \"Reset value of {f}(...) to zero\")",
        fmt_num(x)
    )
}

/// The caveat of a text that uses `temper`, from `source`: its value, or
/// `None` when it has none.
pub(super) fn uses_temper(value: Option<f64>, source: &str) -> String {
    match value {
        Some(v) => {
            format!("uses `temper` = {v} ({source}; golden `temper`, `temper_default`)")
        }
        None => "uses `temper`, whose value is not resolved".to_owned(),
    }
}

/// Where the temperature comes from: the first `.temp` value at `at`.
pub(super) fn temper_from_temp(at: &str) -> String {
    format!("the first `.temp` value, at {at}")
}

/// Where the temperature comes from: `.option tnom` at `at`.
pub(super) fn temper_from_tnom(at: &str) -> String {
    format!("the first run has no `.temp` line, so HSPICE uses `.option tnom`, at {at}")
}

/// Where the temperature comes from: HSPICE's default.
pub(super) const TEMPER_DEFAULT: &str = "HSPICE's default: the first run has no `.temp` line";

/// The chain text of the default temperature.
pub(super) const TEMPER_DEFAULT_STEP: &str =
    "25 (no `.temp` line in the first run: HSPICE's default)";

/// The reason of a `.temp` value that uses `temper`.
pub(super) const TEMP_USES_TEMPER: &str = "the `.temp` value uses `temper`: no value";

/// The caveat of a deck with more than one temperature, the first at `at`.
pub(super) fn more_temperatures(at: &str) -> String {
    format!(
        "the deck sets more than one temperature (`.temp` at {at}): HSPICE runs each one; this value uses the first"
    )
}

/// The caveat of `time` or `hertz` read as 0.
pub(super) fn reads_zero(name: &str) -> String {
    format!("`{name}` reads 0: in a value HSPICE gives it the value at the `.op` point")
}

/// The caveat of an `X`-line override of `name` that `what` (`text` at
/// `at`) beats under GLOBAL, so that `used` (see [`shadow_used`]); `path`
/// is the instance.
pub(super) fn override_shadowed(
    what: &str,
    name: &str,
    text: &str,
    at: &str,
    used: &str,
    path: &str,
) -> String {
    format!(
        "HSPICE does not use this override: under parhier=global {what} `{name}={text}` at {at} wins over it, so {used} (golden `parhier_global`, `nested_global`; resolve_param on `{path}` gives the chain)"
    )
}

/// What the instance uses instead of a shadowed override of `name`.
pub(super) fn shadow_used(name: &str, value: Result<&f64, &str>) -> String {
    match value {
        Ok(v) => format!("the instance uses {name} = {}", fmt_num(*v)),
        Err(why) => format!("the instance's `{name}` has no value ({why})"),
    }
}

/// The caveat of an `X` line at `path` whose `m` (`text`) has the value
/// `v` <= 0.
pub(super) fn m_not_positive(path: &str, text: &str, v: f64) -> String {
    format!(
        "`{path}` has `m={text}` = {v}: HSPICE rejects a multiplier of zero or less on an instance path (golden `m_expr_zero`, `hier_m_zero`)"
    )
}

/// The caveat of a source with no DC value, whose function `fname` at
/// t=0 gives its value.
pub(super) fn source_t0(fname: &str) -> String {
    format!(
        "the line has no DC value: HSPICE's `.op` uses the value of its {fname} at t=0 (golden `src_fn_nodc`, `src_sin_t0`, `src_delay_scale`)"
    )
}

#[cfg(test)]
mod tests {
    use super::{TOO_DEEP, TOO_LARGE, TOO_MUCH};
    use crate::params::budget::{MAX_DEPTH, MAX_EVALS, MAX_STICKY};

    /// The reasons of the limits name the numbers of `budget`.
    #[test]
    fn limit_texts_name_the_limits() {
        assert!(TOO_DEEP.contains(&format!("more than {MAX_DEPTH} levels")));
        assert!(TOO_MUCH.contains(&format!("more than {MAX_EVALS} evaluations")));
        assert!(TOO_LARGE.contains(&format!("more than {MAX_STICKY} `X` lines")));
    }
}
