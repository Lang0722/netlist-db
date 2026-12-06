//! Net keys, and the nets of a definition as the answers read them: the
//! one place that decides which names are ground, which nodes `.connect`
//! joins, whether a net is a port or a `.global` net, and the pins of each
//! net of a definition.
//!
//! A net key is the symbol id of a net name, except that every name that
//! HSPICE reads as ground has the one key [`GROUND_KEY`]. In a definition
//! with `.connect` statements, the nodes that they join are one net, with
//! the key of the node that HSPICE keeps (module `connect`, which holds
//! the rule and the invariants of its result). [`Netlist::def_nets`] gives
//! the view of one definition that the queries ask ([`DefNets`]): the key
//! of a node, whether a net is ground, a `.global` net or a port, the
//! `.connect` net of a key, the name of a net and its pins. Connectivity
//! ([`crate::nets`]), `element_info` and the DSPF reader ([`crate::dspf`],
//! which adds the `*|NET` blocks of a definition to this view:
//! `Netlist::logical_net`) read nets only through it.
//!
//! The joined nets of a definition ([`ConnectUnion`]) are computed on
//! their first use, apart from its pin index: the key of one node does
//! not need the pins. The index ([`NetIndex`]) files the pins of the
//! joined nodes under the key of their net; a definition with no
//! `.connect` does no more work per pin for it.

mod connect;

pub(crate) use connect::{ConnectProblem, ConnectUnion, ConnectedNet, connect_problem};

use crate::{
    Netlist,
    intern::Sym,
    model::{Def, DefId, Element},
    names::{FxMap, FxSet},
};
use std::sync::OnceLock;

/// The names that HSPICE reads as ground, in any letter case (golden
/// `ground_alias`).
pub(crate) const GROUND: [&str; 4] = ["0", "gnd", "gnd!", "ground"];

/// The key of ground in a [`NetIndex`]; the other keys are symbol ids.
pub(crate) const GROUND_KEY: u32 = u32::MAX;

/// A key that no net has.
pub(crate) const NO_KEY: u32 = u32::MAX - 1;

/// `name` is a name of ground (see [`GROUND`]), in any letter case.
pub(crate) fn is_ground_name(name: &str) -> bool {
    GROUND.iter().any(|g| g.eq_ignore_ascii_case(name))
}

/// The symbols of the ground names that the deck has: the rule of
/// [`Netlist::net_key`] as a table, for the loops over all the pins of a
/// definition. It holds the same symbols as the rule because names are
/// interned case-insensitively (`Interner::get` finds `GND` for `gnd`).
/// It is built when it is used: [`crate::dspf::attach_included`] interns
/// names after the load.
struct GroundSyms(Vec<Sym>);

impl GroundSyms {
    fn of(net: &Netlist) -> Self {
        GroundSyms(GROUND.iter().filter_map(|g| net.syms.get(g)).collect())
    }

    /// [`Netlist::net_key`] of `s`.
    fn key(&self, s: Sym) -> u32 {
        if self.0.contains(&s) { GROUND_KEY } else { s.0 }
    }
}

impl Netlist {
    /// The key of net `s` in a [`NetIndex`], before `.connect` (see
    /// [`DefNets::key`]).
    pub(crate) fn net_key(&self, s: Sym) -> u32 {
        if is_ground_name(self.syms.name(s)) {
            GROUND_KEY
        } else {
            s.0
        }
    }

    /// The key of a net name as asked (any letter case): [`NO_KEY`] for a
    /// name that the deck does not have.
    pub(crate) fn asked_key(&self, name: &str) -> u32 {
        if is_ground_name(name) {
            GROUND_KEY
        } else {
            self.syms.get(name).map_or(NO_KEY, |s| s.0)
        }
    }

    /// The net with key `key` has a `.global` name (ground is not one).
    pub(crate) fn is_global_key(&self, key: u32) -> bool {
        key != GROUND_KEY && self.globals.iter().any(|g| g.0 == key)
    }

    /// The nets of definition `def` (see [`DefNets`]).
    pub(crate) fn def_nets(&self, def: DefId) -> DefNets<'_> {
        DefNets {
            net: self,
            def,
            union: self.connect_union(def),
        }
    }

    /// `.connect` statement `c` is in no `.if` branch, or in one that HSPICE
    /// takes or that the query layer cannot evaluate (see
    /// [`Netlist::branch_taken`]).
    pub(crate) fn maybe_taken(&self, c: &crate::model::ConnectDef) -> bool {
        c.branch.and_then(|b| self.branch_taken(b)) != Some(false)
    }

    /// The joined nets of the `.connect` statements of definition `def`
    /// (`None` when it has none that join two nodes).
    fn connect_union(&self, def: DefId) -> Option<&ConnectUnion> {
        self.connect_outcome(def).filter(|u| u.joins())
    }

    /// What the `.connect` statements of definition `def` do (`None` when
    /// it has none), computed on first use: after the load has attached
    /// the included DSPF files, whose blocks use names. A deck with no
    /// `.connect` allocates nothing for them.
    pub(crate) fn connect_outcome(&self, def: DefId) -> Option<&ConnectUnion> {
        let d = &self.defs[def.idx()];
        if d.connects.is_empty() {
            return None;
        }
        let all = self
            .connect_unions
            .get_or_init(|| (0..self.defs.len()).map(|_| OnceLock::new()).collect());
        let union = all[def.idx()].get_or_init(|| {
            let used = self.connect_used(def);
            Box::new(ConnectUnion::of(self, d, &|k| used.contains(&k)))
        });
        Some(union)
    }

    /// The keys of the nodes that the first-run `.connect` statements of
    /// definition `def` name and that the definition uses: a port, a node
    /// of a first-run element line (an `X` line too), or a node of a block
    /// of its included DSPF (whose parasitic lines HSPICE reads as element
    /// lines). Ground is always used: HSPICE was not asked about a
    /// definition with no element on ground. Linear in the pins of the
    /// definition.
    fn connect_used(&self, def: DefId) -> FxSet<u32> {
        let d = &self.defs[def.idx()];
        let named: FxSet<u32> = d
            .connects
            .iter()
            .filter(|c| c.alter.is_none() && self.maybe_taken(c))
            .flat_map(|c| [self.net_key(c.node1), self.net_key(c.node2)])
            .collect();
        let ground = GroundSyms::of(self);
        let pins = live(d).flat_map(|(_, e)| d.element_pins(e));
        let mut used: FxSet<u32> = d
            .ports
            .iter()
            .chain(pins)
            .map(|&n| ground.key(n))
            .filter(|k| named.contains(k))
            .collect();
        used.insert(GROUND_KEY);
        if let Some(dspf) = self.included_dspf(def) {
            used.extend(
                named.iter().filter(|&k| {
                    dspf.by_node.contains_key(k) || dspf.blocks.by_name.contains_key(k)
                }),
            );
        }
        used
    }

    /// The net index of definition `def` (built on first use).
    fn net_index(&self, def: DefId) -> &NetIndex {
        let all = self
            .net_index
            .get_or_init(|| (0..self.defs.len()).map(|_| OnceLock::new()).collect());
        all[def.idx()]
            .get_or_init(|| NetIndex::build(self, &self.defs[def.idx()], self.connect_union(def)))
    }
}

/// The nets of one definition, as every query reads them: the net of a
/// node is ground for a name of ground, else the net that `.connect` joins
/// it to (see [`ConnectUnion`]), else its own. Ports and `.global` names
/// are asked of the key of a net, so a port that `.connect` joins to a
/// node makes the net of both a port. Cheap to make: the pin index is
/// built on the first [`DefNets::pins`].
#[derive(Clone, Copy)]
pub(crate) struct DefNets<'n> {
    net: &'n Netlist,
    def: DefId,
    union: Option<&'n ConnectUnion>,
}

impl<'n> DefNets<'n> {
    /// The definition.
    pub(crate) fn def(&self) -> DefId {
        self.def
    }

    /// The `.connect` statements of the definition join two nodes.
    pub(crate) fn has_connect(&self) -> bool {
        self.union.is_some()
    }

    /// The key of the net of node `s`.
    pub(crate) fn key(&self, s: Sym) -> u32 {
        self.joined(self.net.net_key(s))
    }

    /// The key of the net of a node whose own key is `k` (as
    /// [`Netlist::net_key`] or [`Netlist::asked_key`] give it).
    pub(crate) fn joined(&self, k: u32) -> u32 {
        self.union.map_or(k, |u| u.key(k))
    }

    /// The net `key` is ground.
    pub(crate) fn is_ground(&self, key: u32) -> bool {
        key == GROUND_KEY
    }

    /// The net `key` is a `.global` net.
    pub(crate) fn is_global(&self, key: u32) -> bool {
        self.net.is_global_key(key)
    }

    /// The net `key` is a port of the definition.
    pub(crate) fn is_port(&self, key: u32) -> bool {
        self.ports_on(key).next().is_some()
    }

    /// The positions of the ports of the definition on net `key`, in
    /// order.
    pub(crate) fn ports_on(&self, key: u32) -> impl Iterator<Item = usize> + use<'n> {
        let nets = *self;
        self.net.defs[self.def.idx()]
            .ports
            .iter()
            .enumerate()
            .filter(move |&(_, &p)| nets.key(p) == key)
            .map(|(i, _)| i)
    }

    /// The net with key `key`, when `.connect` statements join its nodes.
    pub(crate) fn connected(&self, key: u32) -> Option<&'n ConnectedNet> {
        self.union?.net(key)
    }

    /// The name in answers of the net with key `key`: `0` for ground, else
    /// the name of the node that HSPICE keeps.
    pub(crate) fn name(&self, key: u32) -> &'n str {
        if key == GROUND_KEY {
            "0"
        } else {
            self.net.syms.name(Sym(key))
        }
    }

    /// The name of the net with key `key` that node `node` is on: the
    /// node's own spelling when the key is the node's, else
    /// [`DefNets::name`] (`0` for ground: a DSPF block named `gnd` holds
    /// other nodes).
    pub(crate) fn name_for(&self, key: u32, node: Sym) -> &'n str {
        if key == self.net.net_key(node) {
            self.net.syms.name(node)
        } else {
            self.name(key)
        }
    }

    /// The name of the net that `.connect` joins node `s` to, when that is
    /// not the node's own net.
    pub(crate) fn moved_to(&self, s: Sym) -> Option<&'n str> {
        let own = self.net.net_key(s);
        let key = self.joined(own);
        (key != own).then(|| self.name(key))
    }

    /// The pins on net `key`: (element, pin of the element), in line
    /// order. The first call builds the pin index of the definition.
    pub(crate) fn pins(&self, key: u32) -> &'n [(u32, u32)] {
        self.net.net_index(self.def).pins_of(key)
    }

    /// The keys of the nets with pins.
    pub(crate) fn keys(&self) -> Vec<u32> {
        self.net.net_index(self.def).keys()
    }
}

/// The pins of one definition by net, built on the first query of the
/// definition, in two passes over its pins (count, then fill). The pins of
/// each net are a range of `pins`, in line order (8 bytes per pin). A
/// definition with many pins for the number of names in the deck keeps the
/// ranges in an array by name id (`dense`, 4 bytes per name); the others in
/// a map (one entry per net). The pins of the nodes that `.connect` joins
/// are under the key of their joined net.
#[derive(Debug, Default)]
pub(crate) struct NetIndex {
    /// By name id, the start of its range, and ground at the end; empty when
    /// `nets` is used.
    dense: Vec<u32>,
    nets: FxMap<u32, (u32, u32)>,
    /// (element, pin of the element)
    pins: Vec<(u32, u32)>,
}

impl NetIndex {
    /// The pins on net `key`: (element, pin of the element), in line order.
    fn pins_of(&self, key: u32) -> &[(u32, u32)] {
        if self.dense.is_empty() {
            return self
                .nets
                .get(&key)
                .map_or(&[], |&(a, b)| &self.pins[a as usize..b as usize]);
        }
        let slot = if key == GROUND_KEY {
            self.dense.len() - 2
        } else {
            key as usize
        };
        match (self.dense.get(slot), self.dense.get(slot + 1)) {
            (Some(&a), Some(&b)) if slot + 1 < self.dense.len() => {
                &self.pins[a as usize..b as usize]
            }
            _ => &[],
        }
    }

    /// The keys of the nets with pins.
    fn keys(&self) -> Vec<u32> {
        if self.dense.is_empty() {
            return self.nets.keys().copied().collect();
        }
        let ground = self.dense.len() - 2;
        (0..self.dense.len() - 1)
            .filter(|&s| self.dense[s] < self.dense[s + 1])
            .map(|s| if s == ground { GROUND_KEY } else { s as u32 })
            .collect()
    }

    /// The index of definition `d`, whose `.connect` statements join the
    /// nets of `union`: dense when it has at least one pin for every 4
    /// names of the deck. The key of a pin is the key of its node, or of
    /// the joined net of its node: two copies of the passes, so that a
    /// definition with no `.connect` does no more work per pin.
    fn build(net: &Netlist, d: &Def, union: Option<&ConnectUnion>) -> NetIndex {
        let total: usize = live(d).map(|(_, e)| d.element_pins(e).len()).sum();
        let ground = GroundSyms::of(net);
        let dense = total * 4 >= net.syms.len();
        match union {
            None => {
                let key = |n: Sym| ground.key(n);
                if dense {
                    Self::build_dense(net, d, total, key)
                } else {
                    Self::build_sparse(d, total, key)
                }
            }
            Some(union) => {
                let key = |n: Sym| union.key(ground.key(n));
                if dense {
                    Self::build_dense(net, d, total, key)
                } else {
                    Self::build_sparse(d, total, key)
                }
            }
        }
    }

    /// The ranges by name id, ground last: the end of each range, then a
    /// fill in reverse line order moves it to the start. `key` gives the
    /// net key of a node.
    fn build_dense(net: &Netlist, d: &Def, total: usize, key: impl Fn(Sym) -> u32) -> NetIndex {
        let names = net.syms.len();
        let slot = |n: Sym| match key(n) {
            GROUND_KEY => names,
            k => k as usize,
        };
        let mut pins = vec![(0_u32, 0_u32); total];
        let mut dense = vec![0_u32; names + 2];
        for (_, e) in live(d) {
            for &n in d.element_pins(e) {
                dense[slot(n) + 1] += 1;
            }
        }
        for s in 1..dense.len() {
            dense[s] += dense[s - 1];
        }
        // `dense[s + 1]` is the end of the range of `s`
        for (i, e) in d.elements.iter().enumerate().rev() {
            if e.alter.is_some() {
                continue;
            }
            for (k, &n) in d.element_pins(e).iter().enumerate().rev() {
                let end = &mut dense[slot(n) + 1];
                *end -= 1;
                pins[*end as usize] = (i as u32, k as u32);
            }
        }
        // now `dense[s + 1]` is the start of `s`: shift down by one
        dense.remove(0);
        dense.push(total as u32);
        NetIndex {
            dense,
            nets: FxMap::default(),
            pins,
        }
    }

    /// A map by net key: count the pins of each net, give each net its
    /// range, then fill in line order. `key` gives the net key of a node.
    fn build_sparse(d: &Def, total: usize, key: impl Fn(Sym) -> u32) -> NetIndex {
        let mut pins = vec![(0_u32, 0_u32); total];
        let mut nets: FxMap<u32, (u32, u32)> = FxMap::default();
        for (_, e) in live(d) {
            for &n in d.element_pins(e) {
                nets.entry(key(n)).or_default().1 += 1;
            }
        }
        let mut at = 0;
        for range in nets.values_mut() {
            let count = range.1;
            *range = (at, at);
            at += count;
        }
        // the end of each range is its cursor
        for (i, e) in live(d) {
            for (k, &n) in d.element_pins(e).iter().enumerate() {
                let range = nets.get_mut(&key(n)).expect("counted");
                pins[range.1 as usize] = (i as u32, k as u32);
                range.1 += 1;
            }
        }
        nets.shrink_to_fit();
        NetIndex {
            dense: Vec::new(),
            nets,
            pins,
        }
    }
}

/// The elements of `d` in the first run (not `.alter` lines), with their
/// indexes.
fn live(d: &Def) -> impl Iterator<Item = (usize, &Element)> {
    d.elements
        .iter()
        .enumerate()
        .filter(|(_, e)| e.alter.is_none())
}

#[cfg(test)]
mod tests {
    use super::{GROUND_KEY, GroundSyms};
    use crate::{Netlist, intern::Interner};

    /// The table of the index and `net_key` agree on every name.
    #[test]
    fn ground_table_is_the_rule() {
        let mut syms = Interner::default();
        let names = ["GND", "x", "Ground", "0", "gnd!", "gnd_1", "00", "ground!"];
        let all: Vec<_> = names.iter().map(|n| syms.intern(n)).collect();
        let net = Netlist::empty(syms);
        let table = GroundSyms::of(&net);
        for s in all {
            assert_eq!(table.key(s), net.net_key(s), "{}", net.syms.name(s));
        }
        assert_eq!(net.net_key(net.syms.get("gnd").unwrap()), GROUND_KEY);
        assert_eq!(net.asked_key("GROUND"), GROUND_KEY);
    }
}
