//! The `.option` values that choose models: `scale`, `scalm`, `defl`, `defw`,
//! `wnflag` and `wl`.
//!
//! The rules on the value of one item ([`bin_number`], [`wnflag_item`],
//! [`wl_item`]) are public: the query tool of `netlist-query` reads the same
//! options from its own model of the deck. Which items each tool reads (its
//! traversal of the levels) is its own.

use crate::{AST, ast::Value};

/// `.option scale` when no item sets it
pub const DEFAULT_SCALE: f64 = 1.0;
/// `.option scalm` when no item sets it
pub const DEFAULT_SCALM: f64 = 1.0;
/// `.option defl` when no item sets it
pub const DEFAULT_DEFL: f64 = 1e-4;
/// `.option defw` when no item sets it
pub const DEFAULT_DEFW: f64 = 1e-4;
/// `.option wnflag` when no item sets it: the bins compare the width per finger
pub const DEFAULT_WNFLAG: bool = true;

/// The value of one `.option` item, as the option rules read it
#[derive(Debug, Clone, Copy)]
pub enum OptionItem<'t> {
    /// no value: `.option wnflag`
    Bare,
    /// a plain number
    Number(f64),
    /// any other value: its text (a number in quotes, a name, an expression)
    Text(&'t str),
}

impl<'t> OptionItem<'t> {
    fn of(value: Option<&'t Value<'_>>) -> Self {
        match value {
            None => Self::Bare,
            Some(Value::Num(x)) => Self::Number(*x),
            Some(Value::Expr(e)) => Self::Text(e),
        }
    }
}

/// The value of `scale`, `scalm`, `defl` or `defw` whose last plain number is
/// `last` (only a plain number sets them). One of 0 or below gives the default
/// back (decks `zd_*`, `zq_*`).
#[inline]
pub fn bin_number(last: Option<f64>, default: f64) -> f64 {
    last.filter(|x| *x > 0.0).unwrap_or(default)
}

/// What one `.option wnflag` item sets: a bare item 1, a number, and a number
/// in quotes count, an expression does not (`None`: decks `opw_*`)
#[inline]
pub fn wnflag_item(item: OptionItem<'_>) -> Option<bool> {
    match item {
        OptionItem::Bare => Some(true),
        OptionItem::Number(x) => Some(x != 0.0),
        OptionItem::Text(e) => e.parse::<f64>().ok().map(|x| x != 0.0),
    }
}

/// What one `.option wl` item sets: only `wl` and `wl=1` set it (decks
/// `opt_wl_*`, `wv_*`)
#[inline]
pub fn wl_item(item: OptionItem<'_>) -> bool {
    matches!(item, OptionItem::Bare | OptionItem::Number(1.0))
}

/// The `.option` values used to choose models
#[derive(Debug, Clone, Copy)]
pub(super) struct Options {
    pub(super) scale: f64,
    pub(super) scalm: f64,
    pub(super) defl: f64,
    pub(super) defw: f64,
    /// `.option wnflag`: whether bins compare the width per finger when the
    /// instance does not say (by default, they do)
    pub(super) wnflag: bool,
    /// `.option wl`: the first value after the model name is W, and the second
    /// one L
    pub(super) wl: bool,
}

impl Options {
    /// The options of the top level and of its active branches `active`. Only
    /// a plain number sets `scale`, `scalm`, `defl` and `defw`, and the last one
    /// wins, wherever it is at that level. HSPICE ignores other values: `'7u'`,
    /// a name, an expression (decks `opt_scale_*`, `opd_*`, `os_*`).
    pub(super) fn new<'a, 's>(ast: &'a AST<'s>, active: &[&'a AST<'s>]) -> Self {
        let options = ast.top_options(active);
        let values = |name: &'static str| {
            options
                .iter()
                .rev()
                .filter(move |(k, _)| k.eq_ignore_ascii_case(name))
                .map(|(_, v)| v.as_ref())
        };
        let number = |name: &'static str, default: f64| {
            let last = values(name).find_map(|v| match v {
                Some(Value::Num(x)) => Some(*x),
                _ => None,
            });
            bin_number(last, default)
        };
        let wnflag = values("wnflag")
            .find_map(|v| wnflag_item(OptionItem::of(v)))
            .unwrap_or(DEFAULT_WNFLAG);
        Self {
            scale: number("scale", DEFAULT_SCALE),
            scalm: number("scalm", DEFAULT_SCALM),
            defl: number("defl", DEFAULT_DEFL),
            defw: number("defw", DEFAULT_DEFW),
            wnflag,
            wl: option_wl(ast),
        }
    }
}

/// `.option wl`. It counts anywhere in the deck: in a subckt that is not used,
/// and in a branch that is not active (see [`wl_item`]), and the last one wins.
/// The levels do not keep their order, so the top level reads as the last one.
fn option_wl(ast: &AST<'_>) -> bool {
    let mut levels = vec![ast];
    let mut at = 0;
    while let Some(&level) = levels.get(at) {
        at += 1;
        levels.extend(level.subckt.values().map(|def| &def.ast));
        for block in &level.cond {
            levels.extend(block.branches.iter().map(|branch| &branch.ast));
        }
    }
    levels
        .iter()
        .flat_map(|level| level.option.iter().rev())
        .find(|(k, _)| k.eq_ignore_ascii_case("wl"))
        .is_some_and(|(_, v)| wl_item(OptionItem::of(v.as_ref())))
}
