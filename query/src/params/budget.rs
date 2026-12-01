//! The budget of one call: how deep names may nest, how large the
//! expressions being evaluated may be, how many expressions and `X` lines
//! one call may read, the work it has done, and the thread with the stack
//! that this budget needs.
//!
//! The other bounds of the query layer are not about recursion and live
//! with their walks: the number of instance paths that `crate::paths::walk`
//! expands, and the hops and the page of `trace_net` (`crate::nets`).

use crate::api::QueryError;
use std::cell::Cell;

/// Name references nested deeper than this (a name whose text uses a name
/// whose text uses …) are unresolved, so that no deck can overflow the
/// stack.
pub(super) const MAX_DEPTH: usize = 256;

/// The largest sum of the heights of the expressions being evaluated: each
/// level of an expression is a frame of the evaluator.
pub(super) const MAX_HEIGHT: usize = 2048;

/// The stack of the thread that answers one query. Names are resolved
/// recursively, up to [`MAX_DEPTH`] levels of a few KiB each (about 12 KiB
/// in a debug build), whatever the stack of the caller: a thread that is
/// not the main thread has 512 KiB on macOS (a Python thread, for one).
/// Only the pages that are used are committed.
const STACK: usize = 64 << 20;

/// The most expressions that one call evaluates (each name definition,
/// each function call with new arguments, each word of a source). A deck
/// whose functions call each other with ever new arguments
/// (`fi(x)='f{i-1}(2*x)+f{i-1}(2*x+1)'`) needs work that doubles with each
/// level; this bound keeps one call to about 0.3 s and 100 MB.
const MAX_EVALS: usize = 100_000;

/// The most `X` lines that the creation-order walks read in one call, over
/// all of them; after that, the check is not done
/// (`crate::params::funcs`).
const MAX_STICKY: usize = 4_000_000;

/// Runs `f` on a thread with a stack of [`STACK`] bytes, and returns what
/// it returns (a panic in `f` goes on in the caller).
pub(super) fn on_big_stack<T: Send>(f: impl FnOnce() -> T + Send) -> Result<T, QueryError> {
    std::thread::scope(|s| {
        let thread = std::thread::Builder::new()
            .name("netlist-params".to_owned())
            .stack_size(STACK)
            .spawn_scoped(s, f)
            .map_err(|e| {
                QueryError::BadArgument(format!(
                    "cannot start the thread that resolves parameters: {e}"
                ))
            })?;
        Ok(thread
            .join()
            .unwrap_or_else(|panic| std::panic::resume_unwind(panic)))
    })
}

/// A count of the steps of one call (the items of lists read, memo
/// lookups, evaluations, `X` lines walked): it grows linearly with the
/// size of the deck and of the expressions that the call reads
/// (`params::tests::work_is_linear`).
#[derive(Debug, Default)]
pub(super) struct Work(Cell<u64>);

impl Work {
    /// Counts `n` steps.
    pub(super) fn step(&self, n: usize) {
        self.0.set(self.0.get().saturating_add(n as u64));
    }

    pub(super) fn get(&self) -> u64 {
        self.0.get()
    }
}

/// The budget of one call (see the module doc), and the work done so far.
#[derive(Debug, Default)]
pub(super) struct Budget {
    pub(super) work: Work,
    /// The expressions evaluated so far (at most [`MAX_EVALS`]).
    evals: usize,
    /// The sum of the heights of the expressions being evaluated.
    height: usize,
    /// The `X` lines that the creation-order walks read in this call.
    sticky_visits: Cell<usize>,
    /// How many times a limit ([`MAX_EVALS`], [`MAX_DEPTH`],
    /// [`MAX_HEIGHT`]) stopped an evaluation. A value computed while this
    /// grew depends on where the limit was met, so it is not memoized.
    limits_hit: usize,
}

impl Budget {
    /// A limit stopped an evaluation.
    pub(super) fn hit_limit(&mut self) {
        self.limits_hit += 1;
    }

    /// How many times a limit stopped an evaluation so far.
    pub(super) fn limits_hit(&self) -> usize {
        self.limits_hit
    }

    /// Counts one more expression to evaluate; `false` past [`MAX_EVALS`].
    pub(super) fn take_eval(&mut self) -> bool {
        self.evals += 1;
        self.work.step(1);
        self.evals <= MAX_EVALS
    }

    /// Whether an expression of height `h` fits, with `depth` names and
    /// functions being evaluated (at most [`MAX_DEPTH`] and [`MAX_HEIGHT`]).
    pub(super) fn fits(&self, depth: usize, h: usize) -> bool {
        depth < MAX_DEPTH && self.height + h <= MAX_HEIGHT
    }

    /// An expression of height `h` starts being evaluated.
    pub(super) fn push_height(&mut self, h: usize) {
        self.height += h;
    }

    /// The expression of height `h` is evaluated.
    pub(super) fn pop_height(&mut self, h: usize) {
        self.height -= h;
    }

    /// Counts `n` `X` lines read by a creation-order walk; `true` past
    /// [`MAX_STICKY`] in this call.
    pub(super) fn sticky_over(&self, n: usize) -> bool {
        self.work.step(n);
        let v = self.sticky_visits.get().saturating_add(n);
        self.sticky_visits.set(v);
        v > MAX_STICKY
    }
}
