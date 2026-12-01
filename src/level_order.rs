//! The netlist order of a level: where each `.if` block sits among the
//! statements of its level ([`BlockPlace`]), and the statements of a level with
//! its active branches in that order ([`in_order`]).

use crate::AST;

/// How many items of each list of a level come before an `.if` block: its
/// place in the netlist order
#[derive(Debug, Clone, Copy)]
pub struct BlockPlace {
    pub param: usize,
    pub func: usize,
    pub model: usize,
    pub instance: usize,
    pub option: usize,
    pub unknown: usize,
}

impl BlockPlace {
    /// The place of a block that comes after the items of `ast` so far
    pub(crate) fn after(ast: &AST<'_>) -> Self {
        Self {
            param: ast.param.len(),
            func: ast.param_func.len(),
            model: ast.model.len(),
            instance: ast.instance.len(),
            option: ast.option.len(),
            unknown: ast.unknown.len(),
        }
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
