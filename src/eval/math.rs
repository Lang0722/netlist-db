//! HSPICE's arithmetic, as measured: the operators, truth, comparisons and
//! built-in functions, on numbers alone (see the rules in [`crate::eval`]).

use super::error::EvalError;
use netlist_expr::near;

/// In an expression, a value is true from this absolute size
const TRUE_FROM: f64 = 1e-28;

/// What a division by zero multiplies by
const DIVIDE_BY_ZERO: f64 = 1e28;

/// A logarithm reads a smaller size as this one
const LOG_FROM: f64 = 1e-28;

/// `exp`, `sinh` and `cosh` read their argument up to this size, as measured
const EXP_LIMIT: f64 = 80.0;

/// The binary operators
#[derive(Debug, Clone, Copy)]
pub(super) enum Op {
    Add,
    Sub,
    Mul,
    Div,
    Pow,
    Lt,
    Le,
    Gt,
    Ge,
    Eq,
    Ne,
    And,
    Or,
}

/// What is being computed: the rules of truth and of `<` and `>` differ in the
/// condition of an `.if` line
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub(super) enum Mode {
    /// a value: an expression of a parameter, an element line, ...
    #[default]
    Value,
    /// the condition of an `.if` or `.elseif` line, and the parameters it reads
    Condition,
}

/// Whether `v` is true: from [`TRUE_FROM`] in a value, any value but 0 in a
/// condition
#[inline]
pub(super) fn truth(v: f64, mode: Mode) -> bool {
    match mode {
        Mode::Condition => v != 0.0,
        Mode::Value => v.abs() >= TRUE_FROM,
    }
}

/// 1 for true, 0 for false
#[inline]
pub(super) fn flag(b: bool) -> f64 {
    if b { 1.0 } else { 0.0 }
}

/// `x op y`. Two values within a relative 1e-13 are equal; in a condition `<`
/// and `>` compare exactly.
#[inline]
pub(super) fn binary(op: Op, x: f64, y: f64, mode: Mode) -> f64 {
    let exact = mode == Mode::Condition;
    match op {
        Op::Add => x + y,
        Op::Sub => x - y,
        Op::Mul => x * y,
        Op::Div if y == 0.0 => x * DIVIDE_BY_ZERO,
        Op::Div => x / y,
        Op::Pow => power(x, y),
        Op::Lt => flag(x < y && (exact || !near(x, y))),
        Op::Le => flag(x < y || near(x, y)),
        Op::Gt => flag(x > y && (exact || !near(x, y))),
        Op::Ge => flag(x > y || near(x, y)),
        Op::Eq => flag(near(x, y)),
        Op::Ne => flag(!near(x, y)),
        Op::And => flag(truth(x, mode) && truth(y, mode)),
        Op::Or => flag(truth(x, mode) || truth(y, mode)),
    }
}

/// `x**y`, as HSPICE computes it: 0 for a zero base and any `y`, and the
/// integer part of `y` for a negative base
fn power(x: f64, y: f64) -> f64 {
    if x == 0.0 {
        0.0
    } else if x < 0.0 {
        x.powf(y.trunc())
    } else {
        x.powf(y)
    }
}

/// `exp`, as HSPICE computes it: its argument stops at [`EXP_LIMIT`] at both ends
fn limited_exp(x: f64) -> f64 {
    x.clamp(-EXP_LIMIT, EXP_LIMIT).exp()
}

/// A logarithm of `|x|`, from [`LOG_FROM`] on, with the negative of the result
/// for `x < 0`
fn signed_log(x: f64, log: fn(f64) -> f64) -> f64 {
    let y = log(x.abs().max(LOG_FROM));
    if x < 0.0 { -y } else { y }
}

/// HSPICE's built-in functions; `None` if `name` is not one
pub(super) fn builtin(name: &str, a: &[f64]) -> Option<Result<f64, EvalError>> {
    let arity = |expected: &'static str| EvalError::Arguments {
        function: name.to_owned(),
        expected,
        found: a.len(),
    };
    let one = |f: fn(f64) -> f64| match a {
        [x] => Ok(f(*x)),
        _ => Err(arity("1")),
    };
    let two = |f: fn(f64, f64) -> f64| match a {
        [x, y] => Ok(f(*x, *y)),
        _ => Err(arity("2")),
    };
    let sgn = |x: f64| {
        if x > 0.0 {
            1.0
        } else if x < 0.0 {
            -1.0
        } else {
            0.0
        }
    };
    Some(match name {
        "sin" => one(f64::sin),
        "cos" => one(f64::cos),
        "tan" => one(f64::tan),
        // (out of range: 0, as measured)
        "asin" => one(|x| if x.abs() > 1.0 { 0.0 } else { x.asin() }),
        "acos" => one(|x| if x.abs() > 1.0 { 0.0 } else { x.acos() }),
        "atan" => one(f64::atan),
        "sinh" => one(|x| (limited_exp(x) - limited_exp(-x)) / 2.0),
        "cosh" => one(|x| (limited_exp(x) + limited_exp(-x)) / 2.0),
        "tanh" => one(f64::tanh),
        "asinh" => one(f64::asinh),
        "acosh" => one(f64::acosh),
        "atanh" => one(f64::atanh),
        // (a negative argument gives the negative of the result for `|x|`)
        "sqrt" => one(|x| x.signum() * x.abs().sqrt()),
        // (its argument stops at 80 at both ends, as measured: deck `f_exp_big`)
        "exp" => one(limited_exp),
        // natural logarithm, as in HSPICE
        // (`log(0)` is the logarithm of 1e-28, as measured: decks `g_log*`)
        "log" | "ln" => one(|x| signed_log(x, f64::ln)),
        "log10" => one(|x| signed_log(x, f64::log10)),
        "abs" => one(f64::abs),
        "floor" => one(f64::floor),
        "ceil" => one(f64::ceil),
        "int" => one(f64::trunc),
        "trunc" => one(f64::trunc),
        "nint" | "round" => one(f64::round),
        "sgn" => one(sgn),
        "db" => one(|x| 20.0 * signed_log(x, f64::log10)),
        // `pow`: the power with the integer part of the exponent;
        // `pwr`: the sign of `x` times `|x|^y`; both 0 for a zero base, as measured
        "pow" => two(|x, y| if x == 0.0 { 0.0 } else { x.powf(y.trunc()) }),
        "pwr" => two(|x, y| {
            if x == 0.0 {
                0.0
            } else {
                x.signum() * x.abs().powf(y)
            }
        }),
        "sign" => two(|x, y| if y >= 0.0 { x.abs() } else { -x.abs() }),
        "fmod" => two(|x, y| x % y),
        "atan2" => two(f64::atan2),
        "hypot" => two(f64::hypot),
        "min" | "max" if a.is_empty() => Err(arity("1 or more")),
        "min" => Ok(a.iter().copied().fold(f64::INFINITY, f64::min)),
        "max" => Ok(a.iter().copied().fold(f64::NEG_INFINITY, f64::max)),
        _ => return None,
    })
}

/// Whether `name` is a statistical function (`agauss`, ...). As HSPICE does in
/// a nominal simulation, such a call gives its first argument.
pub(super) fn is_statistical(name: &str) -> bool {
    matches!(name, "agauss" | "gauss" | "aunif" | "unif" | "limit")
}

/// Functions of node voltages, currents and other simulation results
pub(super) fn is_simulation_function(name: &str) -> bool {
    matches!(
        name,
        "v" | "i"
            | "vr"
            | "vi"
            | "vm"
            | "vp"
            | "vdb"
            | "ir"
            | "ii"
            | "im"
            | "ip"
            | "idb"
            | "par"
            | "str"
            | "lv"
            | "lx"
            | "deriv"
            | "integ"
            | "tdelay"
    ) || ((name.starts_with("lv") || name.starts_with("lx"))
        && name[2..].bytes().all(|b| b.is_ascii_digit()))
}
