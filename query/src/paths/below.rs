//! Instance paths below a scope as another tool writes them: element names
//! joined by a divider character (a DSPF writes `XB0/XI0/MN1`), resolved
//! from one instance down through its `X` lines with the binding rule of
//! the walk ([`BindScope`]). Each prefix of a path is resolved once
//! ([`PathsBelow`]), so the names of a file that share their prefixes cost
//! one hash lookup each.

use super::{ctx::BindScope, elem_names::element_named};
use crate::{
    Netlist,
    model::{ElemIdx, ElemKind},
    names::FxMap,
};

/// An instance below the scope (or the scope itself).
#[derive(Debug, Clone)]
pub(crate) struct Below {
    pub(crate) scope: BindScope,
    /// Its instance path below the scope: the element names, lowercase,
    /// joined by `.` (`""`: the scope).
    pub(crate) path: String,
}

/// Why one name of a path below the scope names no instance.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum MissKind {
    /// The definition has no element of that name.
    NoElement,
    /// The element is a device, not an `X` line.
    NotInstance(ElemIdx),
    /// The `X` line has no visible definition on this path.
    Unbound(ElemIdx),
}

/// A path below the scope that names nothing: the name that fails (its
/// byte range in the path) and the instance it was looked for in.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) struct BelowMiss {
    pub(crate) start: usize,
    pub(crate) end: usize,
    /// The instance (see [`PathsBelow::level`]) whose definition was
    /// searched.
    pub(crate) at: u32,
    pub(crate) why: MissKind,
}

/// An element below the scope: the instance that holds it and its index in
/// the definition of that instance.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) struct BelowElement {
    pub(crate) at: u32,
    pub(crate) elem: ElemIdx,
}

/// The instances below one scope that the paths of a file name, each
/// resolved once.
pub(crate) struct PathsBelow<'n> {
    net: &'n Netlist,
    divider: char,
    /// The instances found; the scope first.
    levels: Vec<Below>,
    /// By path (lowercase, as written with the divider): its instance, or
    /// why it names none.
    prefixes: FxMap<Box<str>, Result<u32, BelowMiss>>,
}

impl<'n> PathsBelow<'n> {
    /// The paths below the instance `scope`, whose names are joined by
    /// `divider`.
    pub(crate) fn new(net: &'n Netlist, scope: BindScope, divider: char) -> Self {
        PathsBelow {
            net,
            divider,
            levels: vec![Below {
                scope,
                path: String::new(),
            }],
            prefixes: FxMap::default(),
        }
    }

    /// Instance `id` (0: the scope).
    pub(crate) fn level(&self, id: u32) -> &Below {
        &self.levels[id as usize]
    }

    /// The number of instances found, the scope included: their ids are
    /// `0..len`.
    pub(crate) fn len(&self) -> usize {
        self.levels.len()
    }

    /// The instance that `path` names (lowercase; names joined by the
    /// divider; `""`: the scope). The longest prefix resolved before is the
    /// start, and each new prefix is kept.
    pub(crate) fn instance(&mut self, path: &str) -> Result<u32, BelowMiss> {
        if path.is_empty() {
            return Ok(0);
        }
        if let Some(&known) = self.prefixes.get(path) {
            return known;
        }
        let step = self.divider.len_utf8();
        let cuts: Vec<usize> = path.match_indices(self.divider).map(|(p, _)| p).collect();
        // the longest known prefix: its instance and the cuts after it
        let mut at = 0;
        let mut next = 0;
        for (k, &c) in cuts.iter().enumerate().rev() {
            match self.prefixes.get(&path[..c]) {
                Some(&Ok(id)) => {
                    at = id;
                    next = k + 1;
                    break;
                }
                Some(&Err(miss)) => {
                    self.prefixes.insert(path.into(), Err(miss));
                    return Err(miss);
                }
                None => {}
            }
        }
        let mut from = if next == 0 { 0 } else { cuts[next - 1] + step };
        for end in cuts[next..]
            .iter()
            .copied()
            .chain(std::iter::once(path.len()))
        {
            let found = self.step(at, &path[from..end], from);
            self.prefixes.insert(path[..end].into(), found);
            at = found?;
            from = end + step;
        }
        Ok(at)
    }

    /// The element that `path` names (lowercase; names joined by the
    /// divider): the last name is an element of the instance that the
    /// names before it make.
    pub(crate) fn element(&mut self, path: &str) -> Result<BelowElement, BelowMiss> {
        let (above, start) = match path.rfind(self.divider) {
            Some(p) => (&path[..p], p + self.divider.len_utf8()),
            None => ("", 0),
        };
        let at = self.instance(above)?;
        let def = self.levels[at as usize].scope.def;
        match element_named(self.net, def, &path[start..]) {
            Some(elem) => Ok(BelowElement { at, elem }),
            None => Err(BelowMiss {
                start,
                end: path.len(),
                at,
                why: MissKind::NoElement,
            }),
        }
    }

    /// The instance that the `X` line `name` (at `start` in the path) of
    /// instance `at` makes.
    fn step(&mut self, at: u32, name: &str, start: usize) -> Result<u32, BelowMiss> {
        let net = self.net;
        let parent = &self.levels[at as usize];
        let def = parent.scope.def;
        let miss = |why| BelowMiss {
            start,
            end: start + name.len(),
            at,
            why,
        };
        let i = element_named(net, def, name).ok_or_else(|| miss(MissKind::NoElement))?;
        let e = &net.defs[def.idx()].elements[i];
        if e.kind != ElemKind::Instance {
            return Err(miss(MissKind::NotInstance(i)));
        }
        let t = e
            .callee
            .and_then(|c| parent.scope.bind(net, c))
            .ok_or_else(|| miss(MissKind::Unbound(i)))?;
        let own = net.syms.name(e.name).to_ascii_lowercase();
        let path = if parent.path.is_empty() {
            own
        } else {
            format!("{}.{own}", parent.path)
        };
        let below = Below {
            scope: parent.scope.child(net, t),
            path,
        };
        self.levels.push(below);
        Ok(self.levels.len() as u32 - 1)
    }
}

#[cfg(test)]
mod tests {
    use super::{MissKind, PathsBelow};
    use crate::{DefLookup, LoadOptions, Netlist, paths::BindScope};
    use std::path::Path;

    #[test]
    fn paths_below_resolve_each_prefix_once() {
        let deck = Path::new(env!("CARGO_MANIFEST_DIR")).join("tests/dspf_hier/pre.sp");
        let net = Netlist::load(&LoadOptions::new(deck)).unwrap();
        let DefLookup::Found(top) = net.find_def("top") else {
            panic!("top");
        };
        let mut tree = PathsBelow::new(&net, BindScope::of_definition(&net, top), '/');
        let xi0 = tree.instance("xb0/xi0").unwrap();
        assert_eq!(tree.level(xi0).path, "xb0.xi0");
        assert_eq!(net.def_display(tree.level(xi0).scope.def), "inv");
        // the scope, `xb0`, `xb0/xi0`
        assert_eq!(tree.len(), 3);
        assert_eq!(tree.instance("xb0/xi0"), Ok(xi0));
        assert_eq!(tree.instance(""), Ok(0));
        let e = tree.element("xb0/xi0/mn1").unwrap();
        assert_eq!(e.at, xi0);
        assert_eq!(tree.len(), 3);
        // a device on the path, and a name that is not there
        let m = tree.instance("xb0/xi0/mn1/x").unwrap_err();
        assert!(matches!(m.why, MissKind::NotInstance(_)), "{m:?}");
        assert_eq!((m.start, m.end), (8, 11));
        let m = tree.element("xb1/xq/mn1").unwrap_err();
        assert_eq!((m.why, m.start, m.end), (MissKind::NoElement, 4, 6));
        assert_eq!(tree.level(m.at).path, "xb1");
        // a miss is kept for the longer paths
        assert_eq!(tree.instance("xb1/xq/a/b").unwrap_err(), m);
        let m = tree.element("xb0/mn9").unwrap_err();
        assert_eq!((m.start, m.end), (4, 7));
    }
}
