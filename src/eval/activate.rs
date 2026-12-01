//! The `.if` blocks of a level: which branch is active for an instance, what it
//! defines, and the netlist order of the statements of a level with its active
//! branches.

use super::{error::EvalError, math::Mode, scope::Scope};
use crate::{AST, BlockPlace, CondBlock};

/// A condition of an `.if` or `.elseif` line that could not be computed
#[derive(Debug)]
pub(crate) struct CondError<'a, 's> {
    pub(crate) block: &'a CondBlock<'s>,
    pub(crate) cond: &'a str,
    pub(crate) error: EvalError,
}

/// What the `.if` blocks of one level give, for one instance of it
#[derive(Debug, Default)]
pub(crate) struct Active<'a, 's> {
    /// the active branches, in netlist order: a branch before those nested in it
    pub(crate) branches: Vec<&'a AST<'s>>,
    pub(crate) errors: Vec<CondError<'a, 's>>,
}

impl Scope<'_> {
    /// Finds the active branch of each `.if` block of `ast`, whose plain
    /// statements this level has defined, and defines what the branches set.
    /// The branches are added to `active` in netlist order. A condition that
    /// cannot be computed leaves its block with no active branch: HSPICE stops
    /// there, and `active.errors` holds it.
    pub(crate) fn activate<'a, 's>(&mut self, ast: &'a AST<'s>, active: &mut Active<'a, 's>) {
        for block in &ast.cond {
            for branch in &block.branches {
                let holds = match branch.cond {
                    Some(text) => self.condition(text),
                    None => Ok(true),
                };
                match holds {
                    Ok(false) => continue,
                    Ok(true) => {
                        let inner = &branch.ast;
                        active.branches.push(inner);
                        self.define_all(&inner.param, &inner.param_func);
                        self.activate(inner, active);
                        let sets = !inner.param.is_empty()
                            || !inner.param_func.is_empty()
                            || !inner.cond.is_empty();
                        if sets {
                            // (the plain statements after the block win)
                            self.define_all(
                                &ast.param[block.at.param..],
                                &ast.param_func[block.at.func..],
                            );
                        }
                    }
                    Err(error) => active.errors.push(CondError {
                        block,
                        cond: branch.cond.unwrap_or_default(),
                        error,
                    }),
                }
                break;
            }
        }
    }

    /// The truth of the condition of an `.if` or `.elseif` line. Any value that
    /// is not 0 is true. HSPICE stops at a condition that reads `temper` or
    /// `time`, also through a parameter (decks `tq_cond_temper`, `tc_*`).
    pub(super) fn condition(&self, text: &str) -> Result<bool, EvalError> {
        let tree = self.session.parse(text)?;
        self.session.set_mode(Mode::Condition);
        let v = self.outermost(|| self.eval_tree(&tree, &[], 0));
        self.session.set_mode(Mode::Value);
        let v = v?;
        if v.is_nan() {
            return Err(EvalError::NotFinite(text.to_owned()));
        }
        Ok(v != 0.0)
    }
}

/// The items of a list of `ast`, and of its active branches `active`, in
/// netlist order. `items` chooses the list, `at` the place of a block in it
/// (one of the fields of [`BlockPlace`]).
pub(crate) fn in_order<'a, 's, T>(
    ast: &'a AST<'s>,
    active: &[&'a AST<'s>],
    items: &impl Fn(&'a AST<'s>) -> &'a [T],
    at: &impl Fn(&BlockPlace) -> usize,
) -> Vec<&'a T> {
    fn walk<'a, 's, T>(
        ast: &'a AST<'s>,
        active: &[&'a AST<'s>],
        next: &mut usize,
        items: &impl Fn(&'a AST<'s>) -> &'a [T],
        at: &impl Fn(&BlockPlace) -> usize,
        out: &mut Vec<&'a T>,
    ) {
        let list = items(ast);
        let mut from = 0;
        for block in &ast.cond {
            let to = at(&block.at);
            out.extend(&list[from..to]);
            from = to;
            for branch in &block.branches {
                // (`active` is in the order of this walk)
                if active
                    .get(*next)
                    .is_some_and(|a| core::ptr::eq(*a, &branch.ast))
                {
                    *next += 1;
                    walk(&branch.ast, active, next, items, at, out);
                }
            }
        }
        out.extend(&list[from..]);
    }
    let mut out = Vec::new();
    walk(ast, active, &mut 0, items, at, &mut out);
    out
}
