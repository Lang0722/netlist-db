//! What all the levels of one hierarchy of [`Scope`](super::Scope)s share:
//! the parsed expressions, the definitions their instances share, the reads
//! past [`HSPICE_READ_REACH`], and the state of the evaluation under way.

use super::{
    error::EvalError,
    identity::Identity,
    lookup::{FarRead, HSPICE_READ_REACH},
    math::Mode,
    parse::{Expr, Parser},
    scope::Statements,
};
use rustc_hash::FxHashMap as HashMap;
use std::{
    cell::{Cell, RefCell},
    rc::Rc,
};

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
    /// what is being computed: a condition of an `.if` line is evaluated with its
    /// own rules (see the documentation of [`crate::eval`])
    mode: Cell<Mode>,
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

    pub(super) fn mode(&self) -> Mode {
        self.mode.get()
    }

    pub(super) fn set_mode(&self, mode: Mode) {
        self.mode.set(mode);
    }
}
