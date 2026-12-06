//! The truth of the `.if` conditions of the branches that hold `.connect`
//! statements ([`Netlist::branch_taken`]).
//!
//! The query layer reads every branch of an `.if` block (diagnostic
//! `if_block`), but HSPICE applies a `.connect` statement of a branch that
//! it does not take nowhere (decks `connect_if_false`,
//! `connect2_if_false_used` of `scripts/hspice_kit/connect`). So the
//! conditions of those branches are evaluated here, with the engine of
//! this module, as a text of the top level. A condition is true when its
//! value is not 0, as the model selector reads it (`netlist_db::eval`).
//!
//! A condition in a subckt can depend on the instance: each instance
//! evaluates it with its own parameters. The answers read the nets of a
//! definition, not of an instance, so such a condition is evaluated only
//! when it names no parameter. A condition that names one, or that has no
//! value, leaves its branch unknown, and the answers apply its statements
//! with a caveat (`crate::connect_notes`).

use super::{
    budget::on_big_stack,
    resolver::{Resolver, Statistical},
    scope::{Scope, Text},
};
use crate::{Netlist, model::ROOT};

impl Netlist {
    /// Whether HSPICE takes the branch `b` of `Netlist::if_branches`:
    /// `None` when the query layer cannot tell (see the module doc). The
    /// first call evaluates all the branches.
    pub(crate) fn branch_taken(&self, b: u32) -> Option<bool> {
        let all = self.if_taken.get_or_init(|| {
            on_big_stack(|| self.branches_taken())
                .unwrap_or_else(|_| vec![None; self.if_branches.len()])
        });
        all.get(b as usize).copied().flatten()
    }

    /// Whether each of `if_branches` is taken (see [`Self::branch_taken`]).
    fn branches_taken(&self) -> Vec<Option<bool>> {
        let mut r = Resolver::new(self, vec![Scope::top()]);
        self.if_branches
            .iter()
            .map(|b| {
                let mut unknown = false;
                for (text, want) in &b.conds {
                    let text = unquoted(text);
                    let value = if b.def != ROOT && names_a_parameter(text) {
                        None
                    } else {
                        let stat = Statistical::Rejected;
                        r.eval_text(text, 0, &[], stat, Text::Body).0.ok()
                    };
                    match value {
                        Some(v) if (v != 0.0) != *want => return Some(false),
                        Some(_) => {}
                        None => unknown = true,
                    }
                }
                (!unknown).then_some(true)
            })
            .collect()
    }
}

/// `text` without the quotes around it (`'p>0'`, `"p>0"`).
fn unquoted(text: &str) -> &str {
    let t = text.trim();
    for q in ['\'', '"'] {
        if let Some(inner) = t.strip_prefix(q).and_then(|t| t.strip_suffix(q))
            && !inner.contains(q)
        {
            return inner;
        }
    }
    t
}

/// The expression `text` names a parameter (or cannot be read).
fn names_a_parameter(text: &str) -> bool {
    netlist_expr::parse(text).map_or(true, |e| !netlist_expr::free_names(&e).is_empty())
}

#[cfg(test)]
mod tests {
    use super::unquoted;

    #[test]
    fn quotes_taken_off() {
        assert_eq!(unquoted(" 'p>0' "), "p>0");
        assert_eq!(unquoted("\"1\""), "1");
        assert_eq!(unquoted("p>0"), "p>0");
        assert_eq!(unquoted("'a'+'b'"), "'a'+'b'");
    }
}
