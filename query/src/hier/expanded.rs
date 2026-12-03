//! The totals of the expanded hierarchy, from the copies of the
//! definitions: the devices by type, the instances, and the parasitic R
//! and C of included DSPF files.

use super::Hier;
use crate::{
    Netlist,
    model::{ElemKind, ROOT, Root},
};
use std::collections::BTreeMap;

/// The expanded totals.
pub(super) struct Totals {
    /// The devices by type.
    pub(super) devices: BTreeMap<String, u64>,
    pub(super) instances: u64,
    /// The parasitic R and C by type.
    pub(super) parasitics: BTreeMap<String, u64>,
}

/// The slot of a device type in [`totals`]; `None` for an `X` line.
fn slot(kind: ElemKind) -> Option<usize> {
    Some(match kind {
        ElemKind::Instance => return None,
        ElemKind::Resistor => 0,
        ElemKind::Capacitor => 1,
        ElemKind::Inductor => 2,
        ElemKind::Vsource => 3,
        ElemKind::Isource => 4,
        ElemKind::Mosfet => 5,
        ElemKind::Bjt => 6,
        ElemKind::Diode => 7,
        ElemKind::Other(c) if c.is_ascii_lowercase() => 8 + (c - b'a') as usize,
        ElemKind::Other(_) => 34,
    })
}

/// The expanded totals of `net`; `None` on overflow. All copies in `hier`
/// are counts. `dspf_defs`: by definition, an included DSPF gives it
/// parasitics.
pub(super) fn totals(net: &Netlist, hier: &Hier, dspf_defs: &[bool]) -> Option<Totals> {
    let mut parasitics: BTreeMap<String, u64> = BTreeMap::new();
    let mut totals = [0_u64; 35];
    let mut names: [&str; 35] = [""; 35];
    let mut instances = 0_u64;
    for (i, d) in net.defs.iter().enumerate() {
        let c = hier.defs[i].copies.count().unwrap_or(0);
        if c == 0 {
            continue;
        }
        if i != ROOT.idx() {
            instances = instances.checked_add(c)?;
        }
        if hier.defs[i].devices == 0 && !dspf_defs[i] {
            continue;
        }
        // the parasitics of the included DSPF files in it
        let counts = net.parasitic_counts.get(i).copied().unwrap_or_default();
        for (kind, n) in [
            ("resistor", counts.resistors),
            ("capacitor", counts.capacitors),
        ] {
            if n > 0 {
                let t = parasitics.entry(kind.to_owned()).or_default();
                *t = t.checked_add(n.checked_mul(c)?)?;
            }
        }
        for e in d.elements.iter().filter(|e| e.alter.is_none()) {
            if let Some(k) = slot(e.kind) {
                totals[k] = totals[k].checked_add(c)?;
                names[k] = e.kind.name();
            }
        }
    }
    if let Root::Subckt(_) = net.root {
        // the root definition is not an instance
        instances -= 1;
    }
    let devices = totals
        .iter()
        .zip(names)
        .filter(|(n, _)| **n > 0)
        .map(|(n, name)| (name.to_owned(), *n))
        .collect();
    Some(Totals {
        devices,
        instances,
        parasitics,
    })
}
