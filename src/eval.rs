//! Values of HSPICE expressions and parameters.
//!
//! Expressions use HSPICE's syntax: numbers with scale factors (`2.5u`),
//! parameters, `+ - * /`, `**` and `^` (power), comparisons, `&&`, `||`, `!`,
//! `cond ? a : b`, built-in functions (`sqrt`, `exp`, `log`, `min`, `max`,
//! `pow`, `pwr`, ...) and functions defined with `.param f(x)='...'`.
//! Statistical functions (`agauss`, `gauss`, `aunif`, `unif`, `limit`) give
//! their nominal value, as in a nominal (not Monte Carlo) simulation.
//!
//! [`Scope`] holds the parameters of one level of the hierarchy, and finds a
//! parameter defined at several levels with HSPICE's rules (measured on
//! HSPICE P-2019.06 with `scripts/hspice_kit`):
//! - At one level, a value passed on the instance line hides the level's
//!   `.param` statements, which hide its `.subckt` defaults.
//! - `.option parhier=global` (the default) takes the level closest to the
//!   top that binds the name, also over a value passed below it;
//!   `parhier=local` takes the level closest to the reader.
//! - The text that wins is evaluated at the level that holds it. So the text
//!   of a value passed is evaluated in the new instance. The values passed
//!   are computed first, in the order of the line.
//! - A text that reads its own name reads that name at the level above
//!   (`w='w*k'`: `w` from above, `k` as usual).
//! - A value passed whose text leads back to it through other names
//!   (`a='c*k'` with `.param c='a*3'`) is evaluated, as a whole, at the level
//!   above. Any other loop is an error. (HSPICE runs a loop of two or more
//!   top-level `.param` lines, and it reads 0 where the loop closes. It stops at
//!   the other loops.)
//! - A chain of parameters can have any length, in any order of the file (decks
//!   `c_*`, `r_*`, `params50k`).
//! - HSPICE reads a name at most [`HSPICE_READ_REACH`] levels above the reader.
//!   This looks like a limit of HSPICE and not a rule, so the value here does not
//!   follow it. A read past it gives a [`FarRead`] (see [`Scope::far_reads`]).
//! - The same order chooses among functions defined with `.param f(x)=...`.
//!   The names and the calls in a function's body are resolved at the level
//!   that holds the function, not where it is called.
//! - A level's `.if` blocks are evaluated for each instance, in the order of the
//!   file. A condition sees the level's plain `.param` statements (also later
//!   ones), the values passed, and the active branches of earlier blocks. The
//!   statements of the active branch take their place in the file, so a later
//!   plain `.param` wins over a branch, and a branch over an earlier one. A value
//!   passed hides them all. (See [`Scope::activate`].)
//!
//! Comparisons and truth, as measured (decks `cmp_*`, `eq_edge`, `tr_*`, `xo_*`):
//! - Two values within a relative 1e-13 are equal, for all six comparisons.
//!   There is no absolute margin: `1e-300==0` is false.
//! - A value is true from an absolute 1e-28. `!x` is true only for 0.
//! - The condition of an `.if` line differs, also in the parameters it reads:
//!   `<` and `>` compare exactly, and any value that is not 0 is true.
//! - `x/0` is `x*1e28`.
//!
//! Functions and operators at their limits, as measured (deck lists `e*`, `x*`):
//! - The argument of `exp` stops at 80 at both ends. `sinh` and `cosh` are computed
//!   from that `exp`.
//! - `log`, `log10` and `db` read `|x|` from 1e-28 on, and give the negative of the
//!   result for `x<0`.
//! - `asin` and `acos` out of range give 0. `pow(0,y)` and `pwr(0,y)` give 0.
//! - `a--b` and `a++b` are an operator and the sign of `b`. Three signs stop.
//!
//! ```
//! use netlist_db::eval::{ParHier, Scope};
//! let mut top = Scope::new(ParHier::Global);
//! top.set("wn", Ok(1e-6));
//! assert_eq!(top.eval_str("2*wn + 100n"), Ok(2.1e-6));
//! ```
//!
//! The modules: `math` (the arithmetic, as measured), `parse` (the syntax),
//! `scope` (the definitions of a level), `lookup` (which level binds a name),
//! `resolve` (the value of a parameter), `interp` (the value of an
//! expression), `activate` (`.if` blocks), `names` (what an expression
//! reads), `top` (the top level of a netlist) and `identity` (the keys that
//! stand for a definition).

mod activate;
mod error;
mod identity;
mod interp;
mod lookup;
mod math;
mod names;
mod parse;
mod resolve;
mod scope;
mod session;
mod top;

pub use error::EvalError;
pub use lookup::{FarRead, HSPICE_READ_REACH, ParHier};
pub use scope::Scope;
pub use top::first_temp;

pub(crate) use activate::{Active, CondError};
pub(crate) use identity::Identity;
pub(crate) use names::{expr_names, function_name, lower};
pub(crate) use resolve::Binding;

/// How many parameters one evaluation follows in a chain at one level (`a='b'`,
/// `b='c'`, ...) before it starts again from the far name, and how deeply an
/// expression may nest. (Inside this module the two uses have their own names,
/// `MAX_CHAIN` and `MAX_NESTING`. The query tool's `MAX_DEPTH` is another
/// limit.)
pub const MAX_DEPTH: usize = 100;

#[cfg(test)]
mod tests;
