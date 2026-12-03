//! The lookup contexts of a walk, and how an `X` line binds in one.
//!
//! An `X` line in an instance binds to a nested definition of the
//! instance's definition, else of the nearest lookup scope above it on the
//! path, else to the top-level definition of that name (see
//! [`crate::hier`]). A context is the list of those scopes, nearest first,
//! cut to the ones that change a lookup ([`canon`]), so that two instances
//! that bind every name the same way share one context id.
//!
//! The hierarchy analysis (`crate::hier`, module `build`) applies the same
//! binding rule with machinery of its own, and the two are kept apart on
//! purpose: it runs once at load over every (definition, context) node of
//! the deck, keeps each scope that nests a called name (a place map for a
//! long context, lookups counted toward its budget, binds cached by
//! context), while this walk follows one path at query time, with contexts
//! cut by [`canon`] and counted toward the budget of the walk. Their work
//! counts are pinned separately (`query/tests/hier/walk_cost.rs`).

use crate::{
    Netlist,
    intern::Sym,
    model::{DefId, ROOT},
};
use std::collections::{HashMap, HashSet};

/// The scope that the `X` lines of one instance bind in: the definition of
/// the instance and its lookup context.
#[derive(Debug, Clone)]
pub(crate) struct BindScope {
    pub(crate) def: DefId,
    /// Its lookup context (see [`Ctxs`]).
    ctx: Vec<DefId>,
}

impl BindScope {
    /// The scope of an instance of `def` with lookup context `ctx`.
    pub(super) fn new(def: DefId, ctx: Vec<DefId>) -> Self {
        BindScope { def, ctx }
    }

    /// The top level of a bare netlist.
    pub(crate) fn top_level() -> Self {
        BindScope {
            def: ROOT,
            ctx: Vec::new(),
        }
    }

    /// An instance of `def` that stands for every instance of it: it sees
    /// the definitions it is written inside, as a nested root does (see
    /// [`root_ctx`]).
    pub(crate) fn of_definition(net: &Netlist, def: DefId) -> Self {
        BindScope {
            def,
            ctx: root_ctx(net, def),
        }
    }

    /// The definition that an `X` line calling `callee` in this instance
    /// binds to (see [`bind_in`]).
    pub(crate) fn bind(&self, net: &Netlist, callee: Sym) -> Option<DefId> {
        bind_in(net, self.def, &self.ctx, callee)
    }

    /// The scope of the instance of `t` that an `X` line of this instance
    /// makes.
    pub(crate) fn child(&self, net: &Netlist, t: DefId) -> BindScope {
        let ctx = if !net.hier.def(t).hot {
            Vec::new()
        } else {
            ctx_below(net, self.def, &self.ctx).unwrap_or_else(|| self.ctx.clone())
        };
        BindScope { def: t, ctx }
    }
}

/// The lookup contexts of a search: the definitions above an instance that
/// are lookup scopes, nearest first, without those that change no lookup
/// (see [`canon`]). Context 0 is empty. Only a hot definition (one whose
/// `X` lines, or those below it, can call a nested name) keeps its context:
/// the others bind every `X` line at the top level.
pub(super) struct Ctxs {
    pub(super) list: Vec<Vec<DefId>>,
    ids: HashMap<Vec<DefId>, u32>,
    /// The scopes in all the contexts.
    pub(super) cells: usize,
}

impl Ctxs {
    pub(super) fn new() -> Self {
        Ctxs {
            list: vec![Vec::new()],
            ids: HashMap::new(),
            cells: 0,
        }
    }

    /// The id of context `ctx`, added when new.
    pub(super) fn id(&mut self, ctx: Vec<DefId>) -> u32 {
        if ctx.is_empty() {
            return 0;
        }
        if let Some(&id) = self.ids.get(&ctx) {
            return id;
        }
        let id = self.list.len() as u32;
        self.cells += ctx.len();
        self.list.push(ctx.clone());
        self.ids.insert(ctx, id);
        id
    }
}

/// The lookup scopes `scopes` (nearest first) without those that change no
/// lookup: a scope is kept when it is the nearest one for a name that it
/// nests. A lookup takes the nearest scope that nests the name, so a scope
/// that is dropped is never taken, and two contexts that bind every name
/// the same way get one id. A context is at most as long as the number of
/// names that are nested somewhere, so a deep chain of scopes that nest the
/// same names has short contexts.
fn canon(net: &Netlist, scopes: impl Iterator<Item = DefId>) -> Vec<DefId> {
    let mut covered: HashSet<Sym> = HashSet::new();
    let mut out = Vec::new();
    for s in scopes {
        let mut new = false;
        for &c in &net.defs[s.idx()].nested {
            let name = net.defs[c.idx()].name;
            if net.def_index.contains_key(&(s, name)) {
                new |= covered.insert(name);
            }
        }
        if new {
            out.push(s);
        }
    }
    out
}

/// The definition that an `X` line calling `callee` in an instance of `def`
/// with lookup context `ctx` binds to: a nested definition of `def`, else of
/// the nearest scope of the context, else the top-level one. An instance of
/// a definition that is not hot binds at the top level.
pub(super) fn bind_in(net: &Netlist, def: DefId, ctx: &[DefId], callee: Sym) -> Option<DefId> {
    let top = || net.def_index.get(&(ROOT, callee)).copied();
    if !net.hier.def(def).hot {
        return top();
    }
    let own = (def != ROOT)
        .then(|| net.def_index.get(&(def, callee)))
        .flatten();
    own.or_else(|| ctx.iter().find_map(|&s| net.def_index.get(&(s, callee))))
        .copied()
        .or_else(top)
}

/// The lookup context that an instance of `def` with context `ctx` gives
/// to the instances of hot definitions that its `X` lines make: when `def`
/// is a lookup scope, `def` and then `ctx` (see [`canon`]); `None` when it
/// is not, and they get `ctx` itself.
pub(super) fn ctx_below(net: &Netlist, def: DefId, ctx: &[DefId]) -> Option<Vec<DefId>> {
    net.hier
        .def(def)
        .scoped
        .then(|| canon(net, std::iter::once(def).chain(ctx.iter().copied())))
}

/// The lookup context of the root `root`: a nested `top` sees the
/// definitions it is written inside, as if it were instantiated in an
/// instance of each, nearest first (golden/NOTES.md, "Choices not probed").
pub(super) fn root_ctx(net: &Netlist, root: DefId) -> Vec<DefId> {
    if !net.hier.def(root).hot {
        return Vec::new();
    }
    let mut parents = Vec::new();
    let mut at = net.defs[root.idx()].parent;
    while let Some(p) = at {
        if net.hier.def(p).scoped {
            parents.push(p);
        }
        at = net.defs[p.idx()].parent;
    }
    canon(net, parents.into_iter())
}
