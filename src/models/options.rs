//! The `.option` values that choose models: `scale`, `scalm`, `defl`, `defw`,
//! `wnflag` and `wl`.

use crate::{AST, ast::Value};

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
        // (the last plain number. One of 0 or below gives the default back: decks
        // `zd_*`, `zq_*`)
        let number = |name: &'static str, default: f64| {
            values(name)
                .find_map(|v| match v {
                    Some(Value::Num(x)) => Some(*x),
                    _ => None,
                })
                .filter(|x| *x > 0.0)
                .unwrap_or(default)
        };
        // (a number in quotes counts here, an expression does not: decks `opw_*`)
        let wnflag = values("wnflag")
            .find_map(|v| match v {
                None => Some(true),
                Some(Value::Num(x)) => Some(*x != 0.0),
                Some(Value::Expr(e)) => e.parse::<f64>().ok().map(|x| x != 0.0),
            })
            .unwrap_or(true);
        Self {
            scale: number("scale", 1.0),
            scalm: number("scalm", 1.0),
            defl: number("defl", 1e-4),
            defw: number("defw", 1e-4),
            wnflag,
            wl: option_wl(ast),
        }
    }
}

/// `.option wl`. It counts anywhere in the deck: in a subckt that is not used,
/// and in a branch that is not active. Only `wl` and `wl=1` set it, and the last
/// one wins (decks `opt_wl_*`, `wv_*`). The levels do not keep their order, so
/// the top level reads as the last one.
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
        .is_some_and(|(_, v)| matches!(v, None | Some(Value::Num(1.0))))
}
