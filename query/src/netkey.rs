//! Net keys and the per-definition net index: the one place that decides
//! which names are ground, which nodes `.connect` joins, and the pins of
//! each net of a definition.
//!
//! A net key is the symbol id of a net name, except that every name that
//! HSPICE reads as ground has the one key [`GROUND_KEY`]. Connectivity
//! ([`crate::nets`]) and the DSPF reader ([`crate::dspf`]) both key nets
//! this way. In a definition with `.connect` statements, the nodes that
//! they join are one net, with the key of the node that HSPICE keeps
//! ([`joined`]): the index files their pins under that key, and
//! [`Netlist::joined_key`] gives it.

mod joined;

pub(crate) use joined::{Joined, JoinedNet};

use crate::{
    Netlist,
    intern::Sym,
    model::{Def, DefId, Element},
    names::FxMap,
};
use std::sync::OnceLock;

/// The names that HSPICE reads as ground, in any letter case (golden
/// `ground_alias`).
pub(crate) const GROUND: [&str; 4] = ["0", "gnd", "gnd!", "ground"];

/// The key of ground in a [`NetIndex`]; the other keys are symbol ids.
pub(crate) const GROUND_KEY: u32 = u32::MAX;

/// A key that no net has.
pub(crate) const NO_KEY: u32 = u32::MAX - 1;

/// `name` is a name of ground (see [`GROUND`]).
fn is_ground_name(name: &str) -> bool {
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
    /// The key of net `s` in a [`NetIndex`].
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

    /// The joined nets of the `.connect` statements of definition `def`
    /// (`None` when it has none that join two nodes).
    pub(crate) fn joined(&self, def: DefId) -> Option<&Joined> {
        if self.defs[def.idx()].connects.is_empty() {
            return None;
        }
        self.net_index(def).joined.as_deref()
    }

    /// The key of the net of a node with key `key` in definition `def`:
    /// the joined net when `.connect` joins the node to others, else `key`.
    pub(crate) fn joined_key(&self, def: DefId, key: u32) -> u32 {
        self.joined(def).map_or(key, |j| j.key(key))
    }

    /// The name in answers of the net with key `key` that a node takes
    /// (see [`Netlist::joined_key`]): `0` for ground, else the name of the
    /// node that HSPICE keeps.
    pub(crate) fn joined_name(&self, key: u32) -> &str {
        if key == GROUND_KEY {
            "0"
        } else {
            self.syms.name(Sym(key))
        }
    }

    /// The net index of definition `def` (built on first use).
    pub(crate) fn net_index(&self, def: DefId) -> &NetIndex {
        let all = self
            .net_index
            .get_or_init(|| (0..self.defs.len()).map(|_| OnceLock::new()).collect());
        all[def.idx()].get_or_init(|| NetIndex::build(self, &self.defs[def.idx()]))
    }
}

/// The pins of one definition by net, built on the first query of the
/// definition, in two passes over its pins (count, then fill). The pins of
/// each net are a range of `pins`, in line order (8 bytes per pin). A
/// definition with many pins for the number of names in the deck keeps the
/// ranges in an array by name id (`dense`, 4 bytes per name); the others in
/// a map (one entry per net). The pins of the nodes that `.connect` joins
/// are under the key of their joined net (`joined`); a definition with no
/// `.connect` pays nothing for this.
#[derive(Debug, Default)]
pub(crate) struct NetIndex {
    /// By name id, the start of its range, and ground at the end; empty when
    /// `nets` is used.
    dense: Vec<u32>,
    nets: FxMap<u32, (u32, u32)>,
    /// (element, pin of the element)
    pins: Vec<(u32, u32)>,
    /// The nets that `.connect` joins.
    joined: Option<Box<Joined>>,
}

impl NetIndex {
    /// The pins on net `key`: (element, pin of the element), in line order.
    pub(crate) fn pins_of(&self, key: u32) -> &[(u32, u32)] {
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
    pub(crate) fn keys(&self) -> Vec<u32> {
        if self.dense.is_empty() {
            return self.nets.keys().copied().collect();
        }
        let ground = self.dense.len() - 2;
        (0..self.dense.len() - 1)
            .filter(|&s| self.dense[s] < self.dense[s + 1])
            .map(|s| if s == ground { GROUND_KEY } else { s as u32 })
            .collect()
    }

    /// The index of definition `d`: dense when it has at least one pin for
    /// every 4 names of the deck. The key of a pin is the key of its node,
    /// or of the joined net of its node when `.connect` joins it: two
    /// copies of the passes, so that a definition with no `.connect` does
    /// no more work per pin.
    fn build(net: &Netlist, d: &Def) -> NetIndex {
        let total: usize = live(d).map(|(_, e)| d.element_pins(e).len()).sum();
        let ground = GroundSyms::of(net);
        let dense = total * 4 >= net.syms.len();
        let joined = if d.connects.is_empty() {
            None
        } else {
            Joined::of(net, d)
        };
        let Some(joined) = joined else {
            let key = |n: Sym| ground.key(n);
            return if dense {
                Self::build_dense(net, d, total, key)
            } else {
                Self::build_sparse(d, total, key)
            };
        };
        let key = |n: Sym| joined.key(ground.key(n));
        let mut index = if dense {
            Self::build_dense(net, d, total, key)
        } else {
            Self::build_sparse(d, total, key)
        };
        index.joined = Some(Box::new(joined));
        index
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
            joined: None,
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
            joined: None,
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
