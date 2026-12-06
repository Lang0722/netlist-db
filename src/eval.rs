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
//!   passed hides them all. (See `Scope::activate`.)
//!
//! Comparisons and truth, as measured (decks `cmp_*`, `eq_edge`, `tr_*`, `xo_*`):
//! - Two values within a relative 1e-13 are equal, for all six comparisons.
//!   There is no absolute margin: `1e-300==0` is false.
//! - A value is true from an absolute 1e-28 (also deck `eng_tiny_true`). `!x`
//!   is true only for 0.
//! - The condition of an `.if` line differs, also in the parameters it reads:
//!   `<` and `>` compare exactly, and any value that is not 0 is true.
//! - `x/0` is `x*1e28`, and `0/0` is 0 (decks `eng_div_zero`, `eng_zero_div_zero`).
//!
//! Functions and operators at their limits, as measured (deck lists `e*`, `x*`):
//! - The argument of `exp` stops at 80 at both ends. `sinh` and `cosh` are computed
//!   from that `exp` (also decks `eng_exp_large`, `eng_exp_huge`).
//! - `log`, `log10` and `db` read `|x|` from 1e-28 on, and give the negative of the
//!   result for `x<0` (also decks `eng_log_zero`, `eng_db_zero`: `db(0)` is -560).
//! - `asin` and `acos` out of range give 0 (also decks `eng_asin_range`,
//!   `eng_acos_range`, where HSPICE warns). `pow(0,y)` and `pwr(0,y)` give 0
//!   (also decks `eng_pow_zero`, `eng_pow_zero_neg`).
//! - `min` and `max` take exactly two arguments (decks `eng_max_three`,
//!   `eng_max_one` of `scripts/hspice_kit/engines`).
//! - `a--b` and `a++b` are an operator and the sign of `b`. Three signs stop.
//!
//! ```
//! use netlist_db::eval::{ParHier, Scope};
//! let mut top = Scope::new(ParHier::Global);
//! top.set("wn", Ok(1e-6));
//! assert_eq!(top.eval_str("2*wn + 100n"), Ok(2.1e-6));
//! ```
//!
//! # The other engine
//!
//! The repository has a second engine for expressions and parameters: the
//! crate `netlist-expr` (`expr/`), used by the query tool through
//! `query/src/params/`. This one serves the model selector ([`crate::models`]).
//! The split is known and kept on purpose for now: merging them is the
//! owner's decision (`docs/ARCHITECTURE.md`, "Two parameter engines"). The
//! decks of `scripts/hspice_kit/engines` measured HSPICE where the arithmetic
//! of the two differed: `x/0`, the truth of a tiny value, `exp` of a large
//! argument, `log` and `db` at 0, `asin` and `acos` out of range, `pow` and
//! `pwr` of a zero base, and `min` and `max` with other than two arguments.
//! Both now give HSPICE's result there. The differences that remain, here
//! first and `netlist-expr` second:
//! - Measured: the condition of an `.if` line has its own rules here (any value
//!   but 0 is true, and `<` and `>` compare exactly). `netlist-expr` has no such
//!   mode: the query tool does not evaluate conditions.
//! - Measured: `asin` and `acos` out of range give 0 with no message; 0 with a
//!   caveat. HSPICE gives 0 with a warning (decks `eng_asin_range`,
//!   `eng_acos_range`).
//! - Not probed: a statistical function evaluates only its first argument; it
//!   evaluates all, and checks their number.
//! - Not probed: a result that is not finite is an error at the end only; at
//!   each step.
//! - Not probed by the engine kit: the grammar. `'` and `"` are white space
//!   (`'1+2'*'3'` is 7), `{` is an error, a `+` at the start of a line
//!   continues it (`1\n+2` is an error), a name can hold `.` and `$`, three
//!   signs (`a---b`) are an error, and a run of operators of any length is
//!   read; `'` groups like a parenthesis (9), `"` is an error, `{}` group,
//!   `\n+` is an addition (3), a name is ASCII letters, digits and `_`, and an
//!   expression is at most 256 deep.
//!
//! `query/tests/selector_agree.rs` checks that the two tools agree on the decks
//! where they must: there every MOSFET has the same model, L and W in both.
//!
//! The modules, in layers: each uses only the layers below it, except the two
//! modules of the evaluation core, which use each other.
//! - Leaves: `limits` (the limits of one evaluation), `error` (why a value
//!   could not be computed), `identity` (the keys that stand for a
//!   definition), `math` (the arithmetic, as measured), `parse` (the syntax)
//!   and `names` (what an expression reads).
//! - The levels: `statements` (the definitions of a level as its lines write
//!   them), `session` (what all the levels of one hierarchy share: parsed
//!   texts, shared definitions, the reads past [`HSPICE_READ_REACH`]),
//!   `scope` ([`Scope`], one level, and the [`ParHier`] rule) and `lookup`
//!   (which level binds a name).
//! - The evaluation core: `resolve` (the value of a parameter) and `interp`
//!   (the value of an expression). They are mutually recursive, and that is
//!   the algorithm: the value of a parameter is its text interpreted at the
//!   level that binds it, and the interpreter reads each name it meets
//!   through `resolve`. So `interp` passes on the `Flow` of `resolve` (why an
//!   inner evaluation gives no value) and `resolve` starts the interpreter in
//!   a `Frame` of `interp`.
//! - Above the core: `activate` (`.if` blocks, whose conditions the core
//!   evaluates) and `top` (the top level of a netlist).
//!
//! `scope` defines [`Scope`]; `lookup`, `resolve`, `interp` and `activate`
//! each add the methods of their layer to it.

mod activate;
mod error;
mod identity;
mod interp;
mod limits;
mod lookup;
mod math;
mod names;
mod parse;
mod resolve;
mod scope;
mod session;
mod statements;
mod top;

pub use error::EvalError;
pub use limits::MAX_DEPTH;
pub use scope::{ParHier, Scope};
pub use session::{FarRead, HSPICE_READ_REACH};
pub use top::first_temp;

pub(crate) use activate::{Active, CondError};
pub(crate) use identity::Identity;
pub(crate) use names::{expr_names, function_name, lower};
pub(crate) use resolve::Binding;

#[cfg(test)]
mod tests;
