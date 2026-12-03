//! What all the levels of one hierarchy of [`Scope`](super::Scope)s share:
//! the parsed expressions, the definitions their instances share, the reads
//! past [`HSPICE_READ_REACH`], and the state of the evaluation under way.

use super::{
    error::EvalError,
    identity::Identity,
    parse::{Expr, Parser},
    statements::Statements,
};
use core::fmt;
use rustc_hash::FxHashMap as HashMap;
use std::{
    cell::{Cell, RefCell},
    rc::Rc,
};

/// How many levels above the reader HSPICE finds a parameter or a function, in both
/// `parhier` modes (decks `*_read_*`, `*_mid_*`, `*_fun_*`, `g_top_*`, `g_self_*`)
pub const HSPICE_READ_REACH: usize = 31;

/// A read of a definition past [`HSPICE_READ_REACH`]. HSPICE does not use that
/// definition: it stops, or under `parhier=global` it takes a nearer value with no
/// message. So the value here can differ from the value that HSPICE simulates.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct FarRead {
    /// the parameter or function, in lowercase
    pub name: String,
    /// how many levels the definition is above the reader, at most
    pub levels: usize,
}

impl fmt::Display for FarRead {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(
            f,
            "`{}` is defined {} levels above a line that reads it. HSPICE reads at most \
             {HSPICE_READ_REACH} levels above: it stops, or it takes a nearer value with no \
             message. So HSPICE can use a different value here",
            self.name, self.levels
        )
    }
}

/// The results of calls of functions: see [`Session::calls`]
pub(super) type Calls = HashMap<(Identity, Vec<u64>), Result<f64, EvalError>>;

/// The state of one hierarchy of levels, kept once for all of them
#[derive(Debug, Default)]
pub(super) struct Session {
    /// what [`Scope::define_shared`](super::Scope) keeps for each definition
    pub(super) shared: RefCell<HashMap<Identity, Statements>>,
    /// parsed expressions
    parsed: RefCell<HashMap<String, Rc<Expr>>>,
    /// the reads past [`HSPICE_READ_REACH`]
    far_reads: RefCell<Vec<FarRead>>,
    /// where the stack was when the outermost evaluation started; 0: no evaluation
    /// is under way
    stack_base: Cell<usize>,
    /// the results of the calls of functions in the outermost evaluation, by
    /// function and values of the arguments. The values of the
    /// parameters do not change in an evaluation, so that a call with the same
    /// values gives the same result. HSPICE reads calls that fan out to 2^26
    /// calls (decks `fn_fan_*`).
    pub(super) calls: RefCell<Calls>,
}

/// Where the stack is now
fn stack_address() -> usize {
    let probe = 0u8;
    core::ptr::from_ref(&probe) as usize
}

impl Session {
    /// `expr`, parsed (once: the parsed expressions are kept)
    pub(super) fn parse(&self, expr: &str) -> Result<Rc<Expr>, EvalError> {
        if let Some(tree) = self.parsed.borrow().get(expr) {
            return Ok(tree.clone());
        }
        let tree = Rc::new(Parser::new(expr).parse()?);
        self.parsed
            .borrow_mut()
            .insert(expr.to_owned(), tree.clone());
        Ok(tree)
    }

    /// Keeps a read of `name` `levels` above its reader if it is past
    /// [`HSPICE_READ_REACH`]
    #[inline]
    pub(super) fn note_read(&self, name: &str, levels: usize) {
        if levels <= HSPICE_READ_REACH {
            return;
        }
        let mut far = self.far_reads.borrow_mut();
        match far.iter_mut().find(|f| f.name == name) {
            Some(f) => f.levels = f.levels.max(levels),
            None => far.push(FarRead {
                name: name.to_owned(),
                levels,
            }),
        }
    }

    /// The reads past [`HSPICE_READ_REACH`] so far, by name
    pub(super) fn far_reads(&self) -> Vec<FarRead> {
        let mut far = self.far_reads.borrow().clone();
        far.sort_by(|a, b| a.name.cmp(&b.name));
        far
    }

    /// Whether an evaluation is under way
    pub(super) fn under_way(&self) -> bool {
        self.stack_base.get() != 0
    }

    /// Starts the outermost evaluation: the measures of the stack and of the calls
    pub(super) fn start(&self) {
        self.stack_base.set(stack_address());
        self.calls.borrow_mut().clear();
    }

    /// Ends the outermost evaluation
    pub(super) fn finish(&self) {
        self.stack_base.set(0);
    }

    /// How much stack the outermost evaluation has used
    pub(super) fn stack_used(&self) -> usize {
        stack_address().abs_diff(self.stack_base.get())
    }
}
