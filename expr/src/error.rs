//! What an evaluation reports besides its value: the [`Caveat`]s on a
//! value and the evaluator's own failures ([`EvalError`]). The built-in
//! functions and the evaluator both make them, so they live below both.

use std::fmt;

/// A note attached to a value: a nominal stand-in, not a fixed number, or
/// a value that HSPICE gives with a warning.
#[derive(Debug, Clone, PartialEq)]
pub enum Caveat {
    /// A statistical function (`agauss`, …) returned its nominal value.
    /// The string is the function name.
    StatisticalNominal(String),
    /// The value uses `temper` (the circuit temperature).
    Temper,
    /// `asin` or `acos` (`function`) had an `argument` out of -1 to 1 and
    /// gave 0. HSPICE does so with a warning ("Reset value of asin(  2.00)
    /// to zero", decks `eng_asin_range`, `eng_acos_range` of
    /// `scripts/hspice_kit/engines`).
    ResetToZero { function: String, argument: f64 },
}

/// Why an expression has no value, as the evaluator itself finds it. A
/// failure of the [`Env`](crate::Env) has the environment's own type
/// ([`Env::Error`](crate::Env::Error)).
#[derive(Debug, Clone, PartialEq)]
pub enum EvalError {
    /// The name is not defined in any visible scope.
    Undefined(String),
    /// Unknown function, or wrong number of arguments.
    BadCall(String),
    /// The math has no finite result (an overflow, …).
    Domain(String),
}

impl fmt::Display for EvalError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            EvalError::Undefined(name) => write!(f, "undefined name '{name}'"),
            EvalError::BadCall(msg) | EvalError::Domain(msg) => f.write_str(msg),
        }
    }
}

impl std::error::Error for EvalError {}
