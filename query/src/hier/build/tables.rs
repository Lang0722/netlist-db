//! What the search reads, computed before it starts: the table of each
//! definition (active, devices, `X` lines), and, by name over every
//! definition a name can bind to, the definitions that an instance path
//! from the root can reach and the hot ones ([`Scopes`]). Each is a pass
//! linear in the definitions and `X` lines.

use crate::{
    Netlist,
    hier::csr::{ByName, Csr},
    intern::Sym,
    model::{DefId, ElemKind, ROOT, Root},
    names::FxSet,
};

/// What the analysis reads of each definition.
pub(in crate::hier) struct DefTable {
    /// In the first run, and neither a duplicate nor inside one.
    pub(in crate::hier) active: Vec<bool>,
    /// The first-run element lines that are not `X` lines (parasitics not
    /// counted), of every first-run definition (an inactive one too, for
    /// its row).
    pub(in crate::hier) devices: Vec<u32>,
    /// The first-run `X` lines (element indices) of each active
    /// definition.
    pub(in crate::hier) x_lines: Csr<u32>,
}

impl DefTable {
    /// The table of `net`, and the names that the first-run `X` lines of
    /// the active definitions call.
    pub(super) fn new(net: &Netlist) -> (DefTable, FxSet<Sym>) {
        let n_defs = net.defs.len();
        // a definition comes after the one it is written inside
        let mut active = vec![false; n_defs];
        for (i, d) in net.defs.iter().enumerate() {
            active[i] =
                d.alter.is_none() && d.dup_of.is_none() && d.parent.is_none_or(|p| active[p.idx()]);
        }
        let mut x_lines = Csr::new(n_defs);
        let mut devices = vec![0_u32; n_defs];
        let mut called: FxSet<Sym> = FxSet::default();
        for (i, d) in net.defs.iter().enumerate() {
            if d.alter.is_none() {
                for (j, e) in d.elements.iter().enumerate() {
                    if e.alter.is_some() {
                        continue;
                    }
                    if e.kind != ElemKind::Instance {
                        devices[i] += u32::from(!e.parasitic);
                    } else if active[i] {
                        x_lines.push(j as u32);
                        called.extend(e.callee);
                    }
                }
            }
            x_lines.end_row();
        }
        let table = DefTable {
            active,
            devices,
            x_lines,
        };
        (table, called)
    }
}

/// The lookup scopes that the binds read, and the definitions whose binds
/// depend on them.
pub(super) struct Scopes {
    /// The lookup scopes that nest each name that some `X` line calls.
    pub(super) nested_in: ByName,
    /// By definition: an `X` line in it or below it (by name, over every
    /// definition a name can bind to) calls a name in `nested_in`. The
    /// others bind the same way in every context: their context is empty.
    pub(super) hot: Vec<bool>,
}

impl Scopes {
    pub(super) fn new(net: &Netlist, x_lines: &Csr<u32>, nested_in: ByName) -> Scopes {
        let hot = hot_defs(net, x_lines, &nested_in);
        Scopes { nested_in, hot }
    }
}

/// By definition: an instance path from the root can reach it (by name,
/// over every definition a name can bind to, so a superset), or it is a
/// definition that a nested `top` is written inside (its context holds
/// them). The cost is linear in the definitions and `X` lines.
pub(super) fn reach_by_name(net: &Netlist, defs: &DefTable) -> Vec<bool> {
    let n_defs = net.defs.len();
    let mut reach = vec![false; n_defs];
    let start = match net.root {
        Root::TopLevel => ROOT,
        Root::Subckt(id) => id,
        Root::None => return reach,
    };
    let mut at = net.defs[start.idx()].parent;
    while let Some(p) = at {
        reach[p.idx()] = true;
        at = net.defs[p.idx()].parent;
    }
    let by_name = ByName::new(|| {
        (1..n_defs)
            .filter(|&i| defs.active[i])
            .map(|i| (net.defs[i].name, DefId(i as u32)))
    });
    reach[start.idx()] = true;
    let mut work = vec![start.idx()];
    let mut done: FxSet<Sym> = FxSet::default();
    while let Some(d) = work.pop() {
        let elements = &net.defs[d].elements;
        for &j in defs.x_lines.row(d) {
            let Some(c) = elements[j as usize].callee else {
                continue;
            };
            if !done.insert(c) {
                continue;
            }
            for &t in by_name.get(c) {
                if !reach[t.idx()] {
                    reach[t.idx()] = true;
                    work.push(t.idx());
                }
            }
        }
    }
    reach
}

/// By definition: an `X` line in it, or in a definition that one of its
/// `X` lines can bind to, and so on down, calls a name in `nested_in`. A
/// name can bind to every definition of that name (top-level or nested
/// anywhere), so this is a superset. An `X` line below a definition that
/// is not hot binds to a top-level definition in every context. The cost
/// is linear in the definitions and `X` lines.
fn hot_defs(net: &Netlist, x_lines: &Csr<u32>, nested_in: &ByName) -> Vec<bool> {
    let n_defs = net.defs.len();
    let mut hot = vec![false; n_defs];
    if nested_in.is_empty() {
        return hot;
    }
    let callees = |d: usize| {
        let elements = &net.defs[d].elements;
        x_lines
            .row(d)
            .iter()
            .filter_map(move |&j| elements[j as usize].callee)
    };
    // the definitions that call each name
    let callers = ByName::new(|| {
        (0..n_defs).flat_map(move |d| callees(d).map(move |c| (c, DefId(d as u32))))
    });
    let mut work: Vec<usize> = (0..n_defs)
        .filter(|&d| callees(d).any(|c| nested_in.contains(c)))
        .collect();
    for &d in &work {
        hot[d] = true;
    }
    let mut done: FxSet<Sym> = FxSet::default();
    while let Some(d) = work.pop() {
        let name = net.defs[d].name;
        if d == ROOT.idx() || !done.insert(name) {
            continue;
        }
        for &c in callers.get(name) {
            if !hot[c.idx()] {
                hot[c.idx()] = true;
                work.push(c.idx());
            }
        }
    }
    hot
}
