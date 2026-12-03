//! The nets that the `.connect` statements of a definition join
//! ([`ConnectUnion`]): the net key that each joined node takes, and what
//! each joined net holds; and what is wrong with the form of one statement
//! ([`connect_problem`]).
//!
//! `.connect node1 node2` makes HSPICE evaluate the two nodes as one node,
//! `node1` replacing `node2`. This is the HSPICE manual's rule, as far as
//! it is known; no form of it was run in HSPICE (`golden/NOTES.md`,
//! "Choices not probed", `.connect`, and the decks of
//! `scripts/hspice_kit/connect/`). The statements of the first run are
//! applied in document order, each to the nets that the statements before
//! it made, so a joined net keeps the name that the net of `node1` has:
//!
//! - `.connect a b`, then `.connect b c`: one net `a` (a chain keeps the
//!   node that everything was connected to);
//! - `.connect a b`, then `.connect c b`: one net `c` (`c` replaces `b`,
//!   which is `a` by then); `.connect a b`, then `.connect c a`: `c`;
//! - a repeated statement, or one whose nodes are one net already
//!   (`.connect a a`, `.connect A a`: names are read in any letter case),
//!   changes nothing;
//! - a net with a name of ground is ground, whichever side of the
//!   statement ground is on: ground keeps its name, so `.connect n 0`
//!   makes `n` ground as `.connect 0 n` does;
//! - else a net with a `.global` name is that `.global` net: the kept
//!   name when it is one, else the first `.global` name in statement
//!   order. A net with two such names (two `.global` names, or one and
//!   ground) is marked: HSPICE can join them at every level, which the
//!   answers do not do.
//!
//! The statements of `.alter` blocks are not applied (answers describe the
//! first run); those of every `.if` branch are (the query layer reads all
//! branches). The work is linear in the statements.
//!
//! This module and its parent use each other: it takes [`GROUND_KEY`] and
//! the key of a name ([`Netlist::net_key`]) from `netkey`, which keeps
//! the union of each definition and reads it in [`super::DefNets`] and the
//! net index.

use crate::{
    Netlist,
    intern::Sym,
    model::{ConnectDef, Def, DefId},
    names::{FxMap, FxSet},
    netkey::GROUND_KEY,
};

/// The joined nets of one definition (see the module doc). What the
/// readers rely on:
///
/// - every value of `to` is a key of `nets`;
/// - a key of `nets` is never a key of `to` (the key of a joined net is
///   its own key);
/// - the key of a joined net is ground when it holds a name of ground,
///   else a `.global` name when it holds one, else the key of the node
///   that HSPICE keeps.
#[derive(Debug, Default)]
pub(crate) struct ConnectUnion {
    /// The key of the joined net of each joined node whose own key is not
    /// the key of that net.
    to: FxMap<u32, u32>,
    /// The joined nets, by their key.
    nets: FxMap<u32, ConnectedNet>,
}

/// One net that `.connect` statements join.
#[derive(Debug, Default)]
pub(crate) struct ConnectedNet {
    nodes: Vec<Sym>,
    stmts: Vec<u32>,
    conflict: bool,
}

impl ConnectedNet {
    /// The names of its nodes, each once (by key), in the order of the
    /// statements (`node1` before `node2`).
    pub(crate) fn nodes(&self) -> &[Sym] {
        &self.nodes
    }

    /// The statements that name its nodes: indexes into `Def::connects`,
    /// in document order.
    pub(crate) fn stmts(&self) -> &[u32] {
        &self.stmts
    }

    /// It holds two names that are one net at every level: two `.global`
    /// names, or one and a name of ground.
    pub(crate) fn conflict(&self) -> bool {
        self.conflict
    }
}

/// The net of each key, as a union-find: the root of a set is the key of
/// the node that its net keeps.
#[derive(Default)]
struct Sets {
    parent: FxMap<u32, u32>,
}

impl Sets {
    /// The root of the set of `k`, with the path to it shortened.
    fn find(&mut self, k: u32) -> u32 {
        let mut root = k;
        while let Some(&p) = self.parent.get(&root) {
            root = p;
        }
        let mut at = k;
        while let Some(&p) = self.parent.get(&at) {
            if p == root {
                break;
            }
            self.parent.insert(at, root);
            at = p;
        }
        root
    }

    /// `kept` replaces `gone`: the set of `gone` joins the set of `kept`,
    /// whose root stays the root.
    fn join(&mut self, kept: u32, gone: u32) {
        let (kept, gone) = (self.find(kept), self.find(gone));
        if kept != gone {
            self.parent.insert(gone, kept);
        }
    }
}

impl ConnectUnion {
    /// The joined nets of definition `d` (in `net`): `None` when no
    /// first-run statement joins two nodes.
    pub(crate) fn of(net: &Netlist, d: &Def) -> Option<ConnectUnion> {
        let mut sets = Sets::default();
        // the statements that join something: (index, key of node1)
        let mut used: Vec<(u32, u32)> = Vec::new();
        // each node once, in statement order
        let mut nodes: Vec<(u32, Sym)> = Vec::new();
        let mut seen: FxSet<u32> = FxSet::default();
        for (i, c) in d.connects.iter().enumerate() {
            let (k1, k2) = (net.net_key(c.node1), net.net_key(c.node2));
            if c.alter.is_some() || k1 == k2 {
                continue;
            }
            for (k, s) in [(k1, c.node1), (k2, c.node2)] {
                if seen.insert(k) {
                    nodes.push((k, s));
                }
            }
            sets.join(k1, k2);
            used.push((i as u32, k1));
        }
        if used.is_empty() {
            return None;
        }
        let mut by_root: FxMap<u32, ConnectedNet> = FxMap::default();
        for &(k, s) in &nodes {
            by_root.entry(sets.find(k)).or_default().nodes.push(s);
        }
        for &(i, k1) in &used {
            by_root
                .get_mut(&sets.find(k1))
                .expect("a set of its nodes")
                .stmts
                .push(i);
        }
        let mut union = ConnectUnion::default();
        for (root, mut cn) in by_root {
            let key = net_key_of(net, root, &mut cn);
            for &s in &cn.nodes {
                let k = net.net_key(s);
                if k != key {
                    union.to.insert(k, key);
                }
            }
            union.nets.insert(key, cn);
        }
        Some(union)
    }

    /// The key of the joined net of a node with key `k` (`k` itself when no
    /// statement joins it to another node).
    #[inline]
    pub(crate) fn key(&self, k: u32) -> u32 {
        self.to.get(&k).copied().unwrap_or(k)
    }

    /// The joined net with key `key`, if a statement joins its nodes.
    pub(crate) fn net(&self, key: u32) -> Option<&ConnectedNet> {
        self.nets.get(&key)
    }
}

/// The key of the joined net `cn`, whose kept node has the key `root`:
/// ground, else a `.global` name, else the kept node (see
/// [`ConnectUnion`]). Marks `cn` when it holds two names that are one net
/// at every level.
fn net_key_of(net: &Netlist, root: u32, cn: &mut ConnectedNet) -> u32 {
    let keys: Vec<u32> = cn.nodes.iter().map(|&s| net.net_key(s)).collect();
    let ground = keys.contains(&GROUND_KEY);
    let globals: Vec<u32> = keys
        .iter()
        .copied()
        .filter(|&k| net.is_global_key(k))
        .collect();
    cn.conflict = globals.len() + usize::from(ground) > 1;
    if ground {
        GROUND_KEY
    } else if globals.contains(&root) {
        root
    } else {
        globals.first().copied().unwrap_or(root)
    }
}

/// What is wrong with the form of a `.connect` statement. When a statement
/// has more than one of these, it has the first in this order: a statement
/// that joins nothing joins no ports, and the manual's rejection of two
/// ports says more than its rule on names with a `.`.
#[derive(Debug, Clone, PartialEq, Eq)]
pub(crate) enum ConnectProblem {
    /// Two names that are one node: nothing to join (a Warning of the
    /// lowering, `connect_same_node`).
    SameNode,
    /// Two ports of the definition: the manual says that HSPICE rejects
    /// the definition (an Error on instance paths, `connect_ports`, see
    /// `crate::rejects`).
    TwoPorts,
    /// A name with a `.`: a node of another level, which the manual
    /// forbids (`node`, the first such name; a Warning of the lowering,
    /// `connect_hier_name`).
    Hierarchical { node: Sym },
}

/// The problem of statement `c` of definition `def`, if it has one (the
/// first of [`ConnectProblem`]'s order).
pub(crate) fn connect_problem(net: &Netlist, def: DefId, c: &ConnectDef) -> Option<ConnectProblem> {
    let ports = &net.defs[def.idx()].ports;
    if net.net_key(c.node1) == net.net_key(c.node2) {
        Some(ConnectProblem::SameNode)
    } else if ports.contains(&c.node1) && ports.contains(&c.node2) {
        Some(ConnectProblem::TwoPorts)
    } else {
        [c.node1, c.node2]
            .into_iter()
            .find(|&n| net.syms.name(n).contains('.'))
            .map(|node| ConnectProblem::Hierarchical { node })
    }
}

#[cfg(test)]
mod tests {
    use super::ConnectUnion;
    use crate::{
        Netlist,
        intern::{Interner, Sym},
        model::{ConnectDef, Def, LocIdx},
        netkey::GROUND_KEY,
    };

    /// The union of the statements `stmts` (`node1 node2`, a `+` before a
    /// statement of an `.alter` block), with the `.global` names
    /// `globals`, and the netlist of its names.
    fn union(stmts: &[&str], globals: &[&str]) -> (Netlist, Option<ConnectUnion>) {
        let mut syms = Interner::default();
        let loc = LocIdx { file: 0, line: 1 };
        let root = syms.intern("");
        let mut d = Def::new(root, None, loc, None);
        for s in stmts {
            let (alter, s) = match s.strip_prefix('+') {
                Some(s) => (Some(1), s),
                None => (None, *s),
            };
            let (a, b) = s.split_once(' ').unwrap();
            d.connects.push(ConnectDef {
                node1: syms.intern(a),
                node2: syms.intern(b),
                loc,
                alter,
                in_if: false,
            });
        }
        for n in ["a", "b", "c", "n", "m", "vdd", "vss"] {
            syms.intern(n);
        }
        let mut net = Netlist::empty(syms);
        net.globals = globals.iter().map(|g| net.syms.get(g).unwrap()).collect();
        let u = ConnectUnion::of(&net, &d);
        if let Some(u) = &u {
            invariants(u);
        }
        (net, u)
    }

    /// The invariants that the doc of [`ConnectUnion`] states.
    fn invariants(u: &ConnectUnion) {
        for to in u.to.values() {
            assert!(u.nets.contains_key(to), "{u:?}");
        }
        for key in u.nets.keys() {
            assert!(!u.to.contains_key(key), "{u:?}");
        }
    }

    /// The kept name of each of `names` after the statements `stmts`, with
    /// the `.global` names `globals` (see [`union`]).
    fn kept(stmts: &[&str], globals: &[&str], names: &[&str]) -> Vec<String> {
        let (net, u) = union(stmts, globals);
        names
            .iter()
            .map(|n| {
                let k = net.net_key(net.syms.get(n).unwrap());
                match u.as_ref().map_or(k, |u| u.key(k)) {
                    GROUND_KEY => "0".to_owned(),
                    k => net.syms.name(Sym(k)).to_owned(),
                }
            })
            .collect()
    }

    #[test]
    fn node1_replaces_node2_in_order() {
        let abc = ["a", "b", "c"];
        assert_eq!(kept(&["a b"], &[], &abc), ["a", "a", "c"]);
        assert_eq!(kept(&["a b", "b c"], &[], &abc), ["a", "a", "a"]);
        assert_eq!(kept(&["b c", "a b"], &[], &abc), ["a", "a", "a"]);
        assert_eq!(kept(&["a b", "c b"], &[], &abc), ["c", "c", "c"]);
        assert_eq!(kept(&["a b", "c a"], &[], &abc), ["c", "c", "c"]);
        assert_eq!(kept(&["a b", "a b", "b a"], &[], &abc), ["a", "a", "c"]);
        // nothing to join
        assert_eq!(kept(&["a a", "A a"], &[], &abc), ["a", "b", "c"]);
        assert!(union(&["a a"], &[]).1.is_none());
        // `.alter` statements are not applied
        assert_eq!(kept(&["a b", "+a c"], &[], &abc), ["a", "a", "c"]);
    }

    #[test]
    fn ground_then_globals_win() {
        let names = ["n", "m", "vdd", "vss"];
        assert_eq!(kept(&["0 n"], &[], &names), ["0", "m", "vdd", "vss"]);
        assert_eq!(kept(&["n gnd"], &[], &names), ["0", "m", "vdd", "vss"]);
        assert_eq!(
            kept(&["n m", "m Ground"], &[], &names),
            ["0", "0", "vdd", "vss"]
        );
        assert_eq!(
            kept(&["n vdd"], &["vdd"], &names),
            ["vdd", "m", "vdd", "vss"]
        );
        // the kept name when it is global, else the first global name
        assert_eq!(
            kept(&["vss n", "vdd n"], &["vdd", "vss"], &names),
            ["vdd", "m", "vdd", "vdd"]
        );
        assert_eq!(
            kept(&["n vss", "n vdd"], &["vdd", "vss"], &names),
            ["vss", "m", "vss", "vss"]
        );
        assert_eq!(kept(&["vdd 0"], &["vdd"], &names), ["n", "m", "0", "vss"]);
        // two names that are one net at every level: marked
        let (net, u) = union(&["vdd 0"], &["vdd"]);
        let u = u.unwrap();
        assert!(
            u.net(net.net_key(net.syms.get("0").unwrap()))
                .unwrap()
                .conflict()
        );
    }
}
