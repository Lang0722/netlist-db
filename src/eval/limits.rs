//! The limits of one evaluation: how deeply an expression nests, how long a
//! chain of parameters one level follows, how much stack an evaluation uses,
//! and how deeply and how often it calls functions defined with `.param f(x)`.
//! `parse`, `resolve` and `interp` check them; `error` names one in a message.

/// How many parameters one evaluation follows in a chain at one level (`a='b'`,
/// `b='c'`, ...) before it starts again from the far name, and how deeply an
/// expression may nest. (Inside this module the two uses have their own names,
/// `MAX_CHAIN` and `MAX_NESTING`. The query tool's `MAX_DEPTH` is another
/// limit.)
pub const MAX_DEPTH: usize = 100;

/// How much stack (in bytes) one evaluation uses before it starts again from the
/// far name, also across levels. A chain that crosses levels is longer than
/// `MAX_CHAIN` (see `resolve`) counts.
pub(super) const STACK_BUDGET: usize = 512 * 1024;

/// How many different calls of functions defined with `.param f(x)` one evaluation
/// can compute
pub(super) const MAX_CALLS: usize = if cfg!(test) { 1 << 12 } else { 1 << 22 };

/// How deeply calls of functions defined with `.param f(x)` can nest
pub(super) const MAX_CALL_DEPTH: usize = 64;
