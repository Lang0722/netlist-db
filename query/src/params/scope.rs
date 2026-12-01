//! The scopes of an instance path, and the kinds of text evaluated in
//! them.

use crate::{
    Netlist,
    intern::Sym,
    model::{DefId, ElemIdx, ROOT},
    paths::Walk,
};

/// One level of the scopes of a path.
#[derive(Debug, Clone)]
pub(super) struct Scope {
    pub(super) def: DefId,
    /// The `X` line that makes the instance: the definition that holds
    /// it and its index there. `None` for the top level and for `top=`.
    pub(super) x: Option<(DefId, ElemIdx)>,
    /// The instance path, lowercase (`""` for the top level).
    pub(super) path: String,
}

impl Scope {
    /// The top level of a bare netlist.
    pub(super) fn top() -> Self {
        Scope {
            def: ROOT,
            x: None,
            path: String::new(),
        }
    }
}

/// Whether [`scopes`] adds the instance that the last `X` line of the
/// path makes.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(super) enum LastLine {
    /// The scopes end at the definition that holds the last element.
    Holder,
    /// The scopes go on into the instance that the last `X` line makes,
    /// when it binds to a definition.
    Instance,
}

/// The scopes of the walked path `w`: the top level, then each instance of
/// the path; with [`LastLine::Instance`], also the instance that the last
/// `X` line makes. With `top=` set to a definition, it comes after the top
/// level, and a nested one after the definitions it is written inside,
/// outermost first, as if instantiated in an instance of each (the rule of
/// the hierarchy analysis for its `X` lines).
pub(super) fn scopes(net: &Netlist, w: &Walk, last: LastLine) -> Vec<Scope> {
    // `top=` and the definitions it is written inside have no instance
    // path: `(outer>deep)`
    let top = |def| Scope {
        def,
        x: None,
        path: if def == ROOT {
            String::new()
        } else {
            format!("({})", net.def_display(def))
        },
    };
    let mut out = Vec::with_capacity(w.defs.len() + 2);
    let mut outer = vec![w.defs[0]];
    while let Some(p) = net.defs[outer[outer.len() - 1].idx()].parent
        && p != ROOT
    {
        outer.push(p);
    }
    if w.defs[0] != ROOT {
        out.push(top(ROOT));
    }
    out.extend(outer.into_iter().rev().map(top));
    let mut path = String::new();
    let extra = (last == LastLine::Instance && w.last_binding.is_some()) as usize;
    let binding = w.last_binding;
    for (k, &(holder, i)) in w.elems.iter().enumerate().take(w.defs.len() - 1 + extra) {
        if !path.is_empty() {
            path.push('.');
        }
        let name = net.syms.name(net.defs[holder.idx()].elements[i].name);
        path.push_str(&name.to_ascii_lowercase());
        let def = w.defs.get(k + 1).copied().or(binding).expect("a binding");
        out.push(Scope {
            def,
            x: Some((holder, i)),
            path: path.clone(),
        });
    }
    out
}

/// The kind of the text being evaluated at a level. It gives the scope of
/// an override's own name, and the instances that evaluate the same text
/// (see `crate::params::funcs`).
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub(super) enum Text {
    /// A text that every instance of the definition of the level evaluates:
    /// an element line, the `m` of an `X` line, a word of a source, a
    /// top-level text.
    Body,
    /// The body `.param` or the `.subckt` default of this name: an
    /// instance evaluates it only when the `X` line that makes the instance
    /// does not override the name (golden `func_sticky_ovr_local`).
    Default(Sym),
    /// An override of this name on the `X` line that makes the level. It
    /// is evaluated in the scope of the new instance, but the name itself
    /// is looked up one level up, in the parent's scope (golden
    /// `ovr_scope_local`, `ovr_self_local`). The instances that this line
    /// makes evaluate it.
    Override(Sym),
    /// The body of a `.param` function, at the level of its definition.
    /// Its calls take the nearest definition, with no creation-order rule
    /// (golden `sticky_lazy_local`: x5.xc.rh, x7.xc.rk).
    Func,
}

/// The instances that evaluate a text: the walk of an override does not
/// depend on the overridden name.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub(super) enum Unit {
    Body,
    Default(Sym),
    Override,
}

impl Text {
    pub(super) fn unit(self) -> Unit {
        match self {
            Text::Override(_) => Unit::Override,
            Text::Default(n) => Unit::Default(n),
            Text::Body | Text::Func => Unit::Body,
        }
    }
}
