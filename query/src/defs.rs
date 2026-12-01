//! Which definition a name names ([`Netlist::find_def`]: the rule of
//! `LoadOptions::top` and of the subckt-name queries), and whether a
//! definition is active.

use crate::{
    Netlist,
    model::{DefId, ROOT},
};
use std::collections::HashSet;

impl Netlist {
    /// True when `id` and every definition it is written inside are active:
    /// in the first run and not a duplicate.
    pub(crate) fn def_active(&self, id: DefId) -> bool {
        let mut at = Some(id);
        while let Some(d) = at {
            let def = &self.defs[d.idx()];
            if def.alter.is_some() || def.dup_of.is_some() {
                return false;
            }
            at = def.parent;
        }
        true
    }

    /// The definition that `name` (any letter case) names: `a>b` is the
    /// nested `b` of the active top-level `a`; a plain name is the active
    /// top-level definition, else the one active nested definition (no
    /// inactive definition around it) with that name. `LoadOptions::top`
    /// and the subckt-name queries use this rule. A definition name can hold
    /// `>` (`bus<1>`), so the name as written is looked up first.
    pub(crate) fn find_def(&self, name: &str) -> DefLookup {
        let name = name.trim();
        let plain = self.find_plain_def(name);
        if plain != DefLookup::NotFound || !name.contains('>') {
            return plain;
        }
        self.find_qualified(ROOT, name)
            .map_or(DefLookup::NotFound, DefLookup::Found)
    }

    /// The active definition that the qualified name `rest` names below
    /// `scope`: `rest` itself, else a definition named by the text before
    /// one of its `>`, then the rest below that one.
    fn find_qualified(&self, scope: DefId, rest: &str) -> Option<DefId> {
        let here = |n: &str| {
            self.syms
                .get(n.trim())
                .and_then(|sym| self.def_index.get(&(scope, sym)))
                .copied()
        };
        here(rest).or_else(|| {
            rest.match_indices('>')
                .find_map(|(p, _)| self.find_qualified(here(&rest[..p])?, &rest[p + 1..]))
        })
    }

    /// [`Netlist::find_def`] for a name that is not qualified.
    fn find_plain_def(&self, name: &str) -> DefLookup {
        let Some(sym) = self.syms.get(name) else {
            return DefLookup::NotFound;
        };
        if let Some(&id) = self.def_index.get(&(ROOT, sym)) {
            return DefLookup::Found(id);
        }
        let nested: Vec<DefId> = (1..self.defs.len())
            .map(|i| DefId(i as u32))
            .filter(|&id| {
                let d = &self.defs[id.idx()];
                d.name == sym && d.parent.is_some() && self.def_active(id)
            })
            .collect();
        match nested.as_slice() {
            [] => DefLookup::NotFound,
            [one] => DefLookup::Found(*one),
            many => {
                let mut names: Vec<String> = many.iter().map(|&id| self.def_display(id)).collect();
                // two active definitions have different qualified names;
                // keep each name once anyway
                let mut seen = HashSet::new();
                names.retain(|n| seen.insert(n.clone()));
                DefLookup::Ambiguous(names)
            }
        }
    }
}

/// What [`Netlist::find_def`] found.
#[derive(Debug, Clone, PartialEq, Eq)]
pub(crate) enum DefLookup {
    Found(DefId),
    NotFound,
    /// Several active nested definitions have the name: their qualified
    /// names, each once, in document order.
    Ambiguous(Vec<String>),
}
