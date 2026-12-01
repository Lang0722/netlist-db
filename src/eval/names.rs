//! Names: their lowercase keys, the functions that `.param` keys define, and
//! the parameters that an expression reads (without evaluating it).

use super::parse::{Expr, Parser};
use rustc_hash::FxHashSet as HashSet;
use std::borrow::Cow;

/// `name` in lowercase, with no copy when it already is
#[inline]
pub(crate) fn lower(name: &str) -> Cow<'_, str> {
    if name.bytes().any(|c| c.is_ascii_uppercase()) {
        Cow::Owned(name.to_ascii_lowercase())
    } else {
        Cow::Borrowed(name)
    }
}

/// The parameters that the expression `expr` reads, lowercase, each once.
/// `None` if it calls one of `functions`, functions defined with `.param
/// f(x)=...` (a function's body reads the parameters of the level that holds
/// it, which depends on the levels above). An expression that is not valid
/// reads nothing: it is an error wherever it is.
pub(crate) fn expr_names(expr: &str, functions: &HashSet<String>) -> Option<Vec<String>> {
    fn walk(e: &Expr, functions: &HashSet<String>, out: &mut Vec<String>) -> Option<()> {
        match e {
            Expr::Num(_) => {}
            Expr::Var(name) => {
                if !out.contains(name) {
                    out.push(name.clone());
                }
            }
            Expr::Neg(a) | Expr::Not(a) => walk(a, functions, out)?,
            Expr::Chain(first, rest) => {
                walk(first, functions, out)?;
                for (_, next) in rest {
                    walk(next, functions, out)?;
                }
            }
            Expr::Cond(c, a, b) => {
                walk(c, functions, out)?;
                walk(a, functions, out)?;
                walk(b, functions, out)?;
            }
            Expr::Call(name, args) => {
                if functions.contains(name) {
                    return None;
                }
                for a in args {
                    walk(a, functions, out)?;
                }
            }
        }
        Some(())
    }
    let mut out = Vec::new();
    if let Ok(tree) = Parser::new(expr).parse() {
        walk(&tree, functions, &mut out)?;
    }
    Some(out)
}

/// The name of the function that the key of a `.param` assignment defines
/// (`f(a, b)`: `f`, lowercase), if it defines one
pub(crate) fn function_name(key: &str) -> Option<String> {
    function_key(key).map(|(name, _)| name)
}

/// `name(a, b)`: the function name and its arguments, lowercase
pub(super) fn function_key(key: &str) -> Option<(String, Vec<String>)> {
    let (name, rest) = key.split_once('(')?;
    let args = rest.strip_suffix(')')?;
    let args = args
        .split(',')
        .map(|a| a.trim().to_ascii_lowercase())
        .filter(|a| !a.is_empty())
        .collect();
    Some((name.trim().to_ascii_lowercase(), args))
}
