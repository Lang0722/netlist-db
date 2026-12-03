//! The name index of the elements of each definition: the element of a
//! name ([`element_named`]), and the elements whose names are prefixes of
//! the rest of a path.

use crate::{
    Netlist,
    intern::Sym,
    model::{DefId, ElemIdx},
};
use std::collections::HashMap;
use std::sync::OnceLock;

/// The first-run elements of one definition by name (the first line of
/// each name), and the length of its longest element name. Built on the
/// first walk through the definition.
#[derive(Debug, Default)]
pub(crate) struct ElemNames {
    index: HashMap<Sym, u32>,
    longest: usize,
}

impl Netlist {
    /// The name index of definition `def` (built on first use).
    fn elem_names(&self, def: DefId) -> &ElemNames {
        let all = self
            .elem_names
            .get_or_init(|| (0..self.defs.len()).map(|_| OnceLock::new()).collect());
        all[def.idx()].get_or_init(|| {
            let mut names = ElemNames::default();
            for (i, e) in self.defs[def.idx()].elements.iter().enumerate() {
                if e.alter.is_some() {
                    continue;
                }
                names.index.entry(e.name).or_insert(i as u32);
                names.longest = names.longest.max(self.syms.name(e.name).len());
            }
            names
        })
    }
}

/// The first-run element of definition `def` named `name` (any letter
/// case; the first line of the name).
pub(crate) fn element_named(net: &Netlist, def: DefId, name: &str) -> Option<ElemIdx> {
    let s = net.syms.get(name)?;
    net.elem_names(def).index.get(&s).map(|&i| i as ElemIdx)
}

/// The elements of definition `def` whose name is a prefix of `rest` that
/// ends at a `.` or at the end: (name length, index), in line order, the
/// first line of each name (HSPICE rejects two lines with one name,
/// diagnostic `duplicate_element`). Only the prefixes up to the longest
/// element name of `def` are looked up, in its name index.
pub(super) fn candidates(net: &Netlist, def: DefId, rest: &str) -> Vec<(usize, ElemIdx)> {
    let names = net.elem_names(def);
    let bytes = rest.as_bytes();
    let scan = (names.longest + 1).min(bytes.len());
    let ends = (1..scan)
        .filter(|&k| bytes[k] == b'.')
        .chain((bytes.len() <= names.longest).then_some(bytes.len()));
    let mut out: Vec<(usize, ElemIdx)> = ends
        .filter_map(|end| {
            let s = net.syms.get(&rest[..end])?;
            names.index.get(&s).map(|&i| (end, i as ElemIdx))
        })
        .collect();
    out.sort_unstable_by_key(|c| c.1);
    out
}
