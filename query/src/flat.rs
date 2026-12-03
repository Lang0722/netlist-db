//! The definitions that an included DSPF flattens ([`Flattened`]): their
//! elements and nets below the instance are named by paths joined by the
//! file's divider (`MXB0/XI0/MN1`, `XB0/mid`), which the path walk reads
//! as instance paths after a miss (see `crate::paths`, module
//! `flattened`). [`crate::dspf::attach_included`] records them.

use crate::{Netlist, intern::Sym, model::DefId, names::FxSet};
use std::sync::OnceLock;

/// One definition whose netlist is an included DSPF.
#[derive(Debug)]
pub(crate) struct Flattened {
    pub(crate) def: DefId,
    /// The DSPF file, as the deck names it.
    pub(crate) file: String,
    /// Its `*|DIVIDER`.
    pub(crate) divider: char,
    /// The prefixes of the names of the definition that end at a divider
    /// (lowercase, with the divider): of its node names and its element
    /// names, also without their first letter. Those of its parasitic
    /// lines come from the read of the file; the others are added on first
    /// use.
    prefixes: OnceLock<FxSet<Box<str>>>,
    parasitic_prefixes: FxSet<Box<str>>,
}

impl Flattened {
    /// The definition `def` whose netlist is the DSPF `file`, with its
    /// divider and the prefixes of the names of its parasitic lines.
    pub(crate) fn new(
        def: DefId,
        file: String,
        divider: char,
        parasitic_prefixes: FxSet<Box<str>>,
    ) -> Self {
        Flattened {
            def,
            file,
            divider,
            prefixes: OnceLock::new(),
            parasitic_prefixes,
        }
    }

    /// A name of the definition starts with `prefix` (lowercase, ending
    /// with the divider): it is a level that the file flattens.
    pub(crate) fn has_prefix(&self, net: &Netlist, prefix: &str) -> bool {
        self.prefixes
            .get_or_init(|| self.collect_prefixes(net))
            .contains(prefix)
    }

    /// The prefixes of the node and element names of the definition.
    fn collect_prefixes(&self, net: &Netlist) -> FxSet<Box<str>> {
        let d = &net.defs[self.def.idx()];
        let mut names: FxSet<Sym> = d.pins.iter().copied().collect();
        names.extend(d.elements.iter().map(|e| e.name));
        let mut out = self.parasitic_prefixes.clone();
        for s in names {
            let name = net.syms.name(s).to_ascii_lowercase();
            let mut add = |n: &str| {
                for (p, _) in n.match_indices(self.divider) {
                    out.insert(n[..p + self.divider.len_utf8()].into());
                }
            };
            add(&name);
            if let Some(c) = name.chars().next() {
                add(&name[c.len_utf8()..]);
            }
        }
        out
    }
}

impl Netlist {
    /// The included DSPF that flattens definition `def`, when there is one.
    pub(crate) fn flattened(&self, def: DefId) -> Option<&Flattened> {
        self.flattened.iter().find(|f| f.def == def)
    }
}
