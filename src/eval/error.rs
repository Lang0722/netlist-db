//! Why a value could not be computed.

use super::interp::MAX_CALLS;
use core::fmt;

/// Why a value could not be computed
#[derive(Debug, Clone, PartialEq)]
pub enum EvalError {
    /// A parameter that is not defined
    Undefined(String),
    /// A function that is not defined
    UnknownFunction(String),
    /// A function called with the wrong number of arguments
    Arguments {
        function: String,
        expected: &'static str,
        found: usize,
    },
    /// Not a valid expression
    Syntax { expr: String, message: String },
    /// A parameter whose value depends on itself
    Recursive(String),
    /// A value only known during a simulation: `v(node)`, `i(elem)`, `time`, ...
    NotStatic(String),
    /// A result that is not a finite number (a division by zero, ...)
    NotFinite(String),
    /// An evaluation that computes more than [`MAX_CALLS`] different calls of
    /// functions: calls that each call the next ones with new values take
    /// exponential time. The name is the function of the last call.
    TooManyCalls(String),
}

impl fmt::Display for EvalError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Undefined(name) => write!(f, "undefined parameter `{name}`"),
            Self::UnknownFunction(name) => write!(f, "unknown function `{name}`"),
            Self::Arguments {
                function,
                expected,
                found,
            } => write!(
                f,
                "`{function}` takes {expected} argument(s), but {found} were given"
            ),
            Self::Syntax { expr, message } => write!(f, "{message} in `{expr}`"),
            Self::Recursive(name) => write!(f, "parameter `{name}` depends on itself"),
            Self::NotStatic(what) => write!(f, "`{what}` is only known during a simulation"),
            Self::NotFinite(expr) => write!(f, "`{expr}` is not a finite number"),
            Self::TooManyCalls(name) => write!(
                f,
                "too many different calls of functions (more than {MAX_CALLS}), the last \
                 one of `{name}`"
            ),
        }
    }
}

impl std::error::Error for EvalError {}
