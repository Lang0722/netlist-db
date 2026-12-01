//! The caveats of a walked path ([`Netlist::path_caveats`]): the lines
//! and definitions on it that make HSPICE reject the deck.

use super::{
    capped::Capped,
    walk::{PathLevel, Walk},
};
use crate::{Netlist, hier::Copies, model::ElemKind};

impl Netlist {
    /// The caveats of an answer about the walked path `w` (beyond
    /// `w.caveats`): HSPICE rejects the deck because of an `X` line on the
    /// path or the element at its end (a node count that is not the port
    /// count, `m` <= 0 as written, a name of more than one line), a call
    /// cycle, or a duplicate definition on the path. One caveat for each
    /// kind, with the number of other lines or definitions of that kind.
    pub(crate) fn path_caveats(&self, w: &Walk) -> Vec<String> {
        [
            self.port_count_caveat(w),
            self.cycle_caveat(w),
            self.m_not_positive_caveat(w),
            self.dup_element_caveat(w),
            self.dup_subckt_caveat(w),
        ]
        .into_iter()
        .flatten()
        .collect()
    }

    /// An `X` line on the path whose node count is not the port count of
    /// the definition it binds to (golden `hier_port_more`,
    /// `hier_port_fewer`).
    fn port_count_caveat(&self, w: &Walk) -> Option<String> {
        let mut ports = Capped::new("`X` line");
        for ((at, j), binding) in w.lines_with_bindings() {
            let holder = &self.defs[at.idx()];
            let x = &holder.elements[j];
            if x.kind != ElemKind::Instance {
                continue;
            }
            if let Some(b) = binding {
                let (nodes, ports_n) =
                    (holder.element_pins(x).len(), self.defs[b.idx()].ports.len());
                if nodes != ports_n {
                    ports.add(|| {
                        format!(
                            "`{}` has {nodes} nodes, but subckt `{}` has {ports_n} ports: HSPICE rejects the deck (diagnostic `port_count_mismatch`)",
                            self.syms.name(x.name),
                            self.def_display(b)
                        )
                    });
                }
            }
        }
        ports.done()
    }

    /// A definition of an instance on the path (or of the one the last `X`
    /// line makes) in or below a call cycle.
    fn cycle_caveat(&self, w: &Walk) -> Option<String> {
        let d = w
            .instances()
            .map(PathLevel::def)
            .find(|d| self.hier.defs[d.idx()].copies == Copies::Cycle)?;
        Some(format!(
            "subckt `{}` is in or below a call cycle (diagnostic `subckt_cycle`): HSPICE rejects this deck",
            self.def_display(d)
        ))
    }

    /// `m` <= 0 on the element or on an `X` line of the path.
    fn m_not_positive_caveat(&self, w: &Walk) -> Option<String> {
        let m = self.syms.get("m")?;
        let mut ms = Capped::new("line");
        for (at, k) in w.elements() {
            let holder = &self.defs[at.idx()];
            let x = &holder.elements[k];
            if let Some(text) = self.m_not_positive(holder, x, m) {
                ms.add(|| {
                    format!(
                        "`{}` has `m={text}`: HSPICE rejects a multiplier of zero or less on an instance path (diagnostic `m_not_positive`)",
                        self.syms.name(x.name)
                    )
                });
            }
        }
        ms.done()
    }

    /// A name of more than one line of its definition: the walk took the
    /// first line.
    fn dup_element_caveat(&self, w: &Walk) -> Option<String> {
        let mut dups = Capped::new("name");
        for (at, k) in w.elements() {
            let x = &self.defs[at.idx()].elements[k];
            if self.hier.dup_element(at, x.name) {
                let why = if self.defs[at.idx()].has_if {
                    "the lines can be in different `.if` branches"
                } else {
                    "HSPICE rejects this deck"
                };
                dups.add(|| {
                    format!(
                        "`{}` names more than one element line in `{}`: {why} (diagnostic `duplicate_element`). This answer uses the first line",
                        self.syms.name(x.name),
                        self.def_display(at)
                    )
                });
            }
        }
        dups.done()
    }

    /// A definition on the path that is defined more than once.
    fn dup_subckt_caveat(&self, w: &Walk) -> Option<String> {
        let mut defs = Capped::new("subckt");
        for on_path in w.instances().map(PathLevel::def) {
            if self.defs[on_path.idx()].first_dup.is_some() {
                defs.add(|| {
                    format!(
                        "HSPICE rejects this deck: subckt `{}` is defined more than once (golden `dup_subckt`). Queries use the first definition",
                        self.def_display(on_path)
                    )
                });
            }
        }
        defs.done()
    }
}
