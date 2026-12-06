//! The nets that the `.connect` statements of a definition join
//! ([`ConnectUnion`]): the net key that each joined node takes, and what
//! each joined net holds; and what is wrong with the form of one statement
//! ([`connect_problem`]).
//!
//! `.connect node1 node2` makes HSPICE evaluate the two nodes as one node.
//! The statements of the first run are applied in document order. The
//! rule of the name that a joined net keeps was measured (decks of
//! `scripts/hspice_kit/connect`, `golden/NOTES.md`, "Nodes and nets"):
//! the nodes that statements join make groups, and each group keeps the
//! name of its oldest part.
//!
//! - Two nodes in no group make a new group, named `node1`
//!   (`connect_basic`).
//! - A node in no group joins the group of the other node, which keeps its
//!   name, on either side of the statement: `.connect a b`, then `.connect
//!   b c`, `.connect c b` or `.connect c a` give one net `a`
//!   (`connect_chain`, `connect_second_kept`, `connect_first_replaced`),
//!   and `.connect b c`, then `.connect a b`, one net `b`
//!   (`connect_chain_rev`).
//! - Two groups make one group named by the older one, whatever the order
//!   of the names and the size of the groups (`connect2_two_groups`,
//!   `connect2_groups_rev`, `connect2_group_sizes`).
//!
//! So a joined net keeps `node1` of its first statement. HSPICE writes
//! each statement as "Node `node2` is replaced by node `node1`" all the
//! same. A repeated statement, or one whose nodes are one net already
//! (`.connect a a`, `.connect A a`: names are read in any letter case),
//! changes nothing.
//!
//! Ground follows the same rule: `.connect 0 n` makes `n` ground
//! (`connect_ground_first`), and so does `.connect b a` after `.connect 0
//! a` (`connect3_ground_group_second`). But when ground is not the kept
//! name of its net (`.connect n 0`, or `.connect a b` then `.connect 0
//! a`), HSPICE replaces ground, finds no element on it, and rejects the
//! deck (`connect_ground_second`, `connect3_ground_joins_group`). Such a
//! statement is marked ([`ConnectUnion::ground_lost`]); the answers read
//! the net as ground all the same.
//!
//! A net with a name of ground is ground. Else the kept name says what the
//! net is, also in a subckt (measured): a `.global` name kept makes the
//! net that `.global` net (`connect3_global_first`, and
//! `connect2_two_globals_used` for two `.global` names), and a local name
//! kept makes the net local, so a `.global` name that it replaces is that
//! local net in this definition, and is not the `.global` net there
//! (`connect2_global_used`, `connect3_global_joins_group`). The `.global`
//! net of the other levels does not change.
//!
//! A statement that names a node that no element line, no port and no
//! DSPF block of its definition uses joins nothing: HSPICE ignores it
//! with a warning, whichever side the name is on (`connect_unused_node`,
//! `connect2_unused_first`; in a subckt, a `.global` name that no element
//! of the subckt uses, `connect_global`, `connect_two_globals`). Another
//! `.connect` line does not make a name used (`connect3_through_unused`),
//! and an `X` line does (`connect3_used_by_x`). The caller says which
//! names are used ([`Netlist::connect_used`]).
//!
//! The statements of `.alter` blocks are not applied (answers describe the
//! first run), nor those of an `.if` branch that HSPICE does not take
//! (`connect_if_false`, `connect2_if_false_used`; see
//! [`Netlist::branch_taken`]). A branch whose condition the query layer
//! cannot evaluate is applied, with a caveat. The work is linear in the
//! statements.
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
///   else the key of the node that HSPICE keeps (the root of its group).
#[derive(Debug, Default)]
pub(crate) struct ConnectUnion {
    /// The key of the joined net of each joined node whose own key is not
    /// the key of that net.
    to: FxMap<u32, u32>,
    /// The joined nets, by their key.
    nets: FxMap<u32, ConnectedNet>,
    /// The first-run statements that name a node that the definition does
    /// not use: (index into `Def::connects`, the first such node).
    unused: Vec<(u32, Sym)>,
    /// The statements that make ground part of a net that keeps another
    /// name: (index into `Def::connects`, the key of that name).
    ground_lost: Vec<(u32, u32)>,
}

/// One net that `.connect` statements join.
#[derive(Debug, Default)]
pub(crate) struct ConnectedNet {
    nodes: Vec<Sym>,
    stmts: Vec<u32>,
    ground_lost: bool,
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

    /// It holds ground and keeps another name: HSPICE rejects the deck
    /// (the answers read it as ground).
    pub(crate) fn ground_lost(&self) -> bool {
        self.ground_lost
    }
}

/// The groups of the joined keys, as a union-find: the root of a set is
/// the key of the node that its net keeps, and has the order in which its
/// group was made.
#[derive(Default)]
struct Sets {
    parent: FxMap<u32, u32>,
    /// By root: when its group was made (0 for the first).
    born: FxMap<u32, u32>,
    /// The number of groups made.
    made: u32,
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

    /// The root of the group of `k`, if `k` is in one.
    fn group(&mut self, k: u32) -> Option<u32> {
        let root = self.find(k);
        self.born.contains_key(&root).then_some(root)
    }

    /// `.connect` of the nodes with keys `k1` and `k2` (two keys): see
    /// the module doc.
    fn connect(&mut self, k1: u32, k2: u32) {
        match (self.group(k1), self.group(k2)) {
            (None, None) => {
                self.born.insert(k1, self.made);
                self.made += 1;
                self.parent.insert(k2, k1);
            }
            (Some(root), None) => {
                self.parent.insert(k2, root);
            }
            (None, Some(root)) => {
                self.parent.insert(k1, root);
            }
            (Some(a), Some(b)) if a != b => {
                let (old, young) = if self.born[&a] < self.born[&b] {
                    (a, b)
                } else {
                    (b, a)
                };
                self.born.remove(&young);
                self.parent.insert(young, old);
            }
            (Some(_), Some(_)) => {}
        }
    }
}

impl ConnectUnion {
    /// The joined nets of definition `d` (in `net`), whose nodes with a key
    /// in `used` are used (see the module doc).
    pub(crate) fn of(net: &Netlist, d: &Def, used: &dyn Fn(u32) -> bool) -> ConnectUnion {
        let mut union = ConnectUnion::default();
        let mut sets = Sets::default();
        // the statements that join something: (index, key of node1)
        let mut joins: Vec<(u32, u32)> = Vec::new();
        // each node once, in statement order
        let mut nodes: Vec<(u32, Sym)> = Vec::new();
        let mut seen: FxSet<u32> = FxSet::default();
        for (i, c) in d.connects.iter().enumerate() {
            let (k1, k2) = (net.net_key(c.node1), net.net_key(c.node2));
            if c.alter.is_some() || k1 == k2 || !net.maybe_taken(c) {
                continue;
            }
            if let Some(&(_, s)) = [(k1, c.node1), (k2, c.node2)]
                .iter()
                .find(|&&(k, _)| !used(k))
            {
                union.unused.push((i as u32, s));
                continue;
            }
            for (k, s) in [(k1, c.node1), (k2, c.node2)] {
                if seen.insert(k) {
                    nodes.push((k, s));
                }
            }
            let ground_kept = sets.find(GROUND_KEY) == GROUND_KEY;
            sets.connect(k1, k2);
            let root = sets.find(GROUND_KEY);
            if ground_kept && root != GROUND_KEY {
                union.ground_lost.push((i as u32, root));
            }
            joins.push((i as u32, k1));
        }
        let mut by_root: FxMap<u32, ConnectedNet> = FxMap::default();
        for &(k, s) in &nodes {
            by_root.entry(sets.find(k)).or_default().nodes.push(s);
        }
        for &(i, k1) in &joins {
            by_root
                .get_mut(&sets.find(k1))
                .expect("a set of its nodes")
                .stmts
                .push(i);
        }
        for (root, mut cn) in by_root {
            let key = net_key_of(net, root, &cn);
            cn.ground_lost = key == GROUND_KEY && root != GROUND_KEY;
            for &s in &cn.nodes {
                let k = net.net_key(s);
                if k != key {
                    union.to.insert(k, key);
                }
            }
            union.nets.insert(key, cn);
        }
        union
    }

    /// A first-run statement joins two nodes.
    pub(crate) fn joins(&self) -> bool {
        !self.nets.is_empty()
    }

    /// The first-run statements that name a node that the definition does
    /// not use: (index into `Def::connects`, the first such node). HSPICE
    /// ignores them.
    pub(crate) fn unused(&self) -> &[(u32, Sym)] {
        &self.unused
    }

    /// The statements that make ground part of a net that keeps another
    /// name: (index into `Def::connects`, the key of that name). HSPICE
    /// rejects the deck.
    pub(crate) fn ground_lost(&self) -> &[(u32, u32)] {
        &self.ground_lost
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
/// ground, else the kept node (see [`ConnectUnion`]).
fn net_key_of(net: &Netlist, root: u32, cn: &ConnectedNet) -> u32 {
    if cn.nodes.iter().any(|&s| net.net_key(s) == GROUND_KEY) {
        GROUND_KEY
    } else {
        root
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
                branch: None,
            });
        }
        for n in ["a", "b", "c", "d", "e", "n", "m", "vdd", "vss"] {
            syms.intern(n);
        }
        let mut net = Netlist::empty(syms);
        net.globals = globals.iter().map(|g| net.syms.get(g).unwrap()).collect();
        let u = ConnectUnion::of(&net, &d, &|_| true);
        invariants(&u);
        (net, u.joins().then_some(u))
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
    fn the_oldest_group_keeps_its_name() {
        // the decks of `scripts/hspice_kit/connect` named here
        let abc = ["a", "b", "c"];
        // `connect_basic`
        assert_eq!(kept(&["a b"], &[], &abc), ["a", "a", "c"]);
        // `connect_chain`, `connect_chain_rev`
        assert_eq!(kept(&["a b", "b c"], &[], &abc), ["a", "a", "a"]);
        assert_eq!(kept(&["b c", "a b"], &[], &abc), ["b", "b", "b"]);
        // `connect_second_kept`, `connect_first_replaced`
        assert_eq!(kept(&["a b", "c b"], &[], &abc), ["a", "a", "a"]);
        assert_eq!(kept(&["a b", "c a"], &[], &abc), ["a", "a", "a"]);
        assert_eq!(kept(&["a b", "a b", "b a"], &[], &abc), ["a", "a", "c"]);
        // two groups: the older one's name, whatever the order of the
        // names (`connect2_two_groups`, `connect2_groups_rev`) and the
        // sizes (`connect2_group_sizes`)
        let abcde = ["a", "b", "c", "d", "e"];
        let four = ["a", "a", "a", "a", "e"];
        assert_eq!(kept(&["a b", "c d", "b d"], &[], &abcde), four);
        assert_eq!(kept(&["a b", "c d", "d b"], &[], &abcde), four);
        assert_eq!(kept(&["a b", "c d", "e c", "a d"], &[], &abcde), ["a"; 5]);
        // a group of three that joins an older group of two
        assert_eq!(kept(&["d e", "a b", "c a", "a d"], &[], &abcde), ["d"; 5]);
        // nothing to join
        assert_eq!(kept(&["a a", "A a"], &[], &abc), ["a", "b", "c"]);
        assert!(union(&["a a"], &[]).1.is_none());
        // `.alter` statements are not applied
        assert_eq!(kept(&["a b", "+a c"], &[], &abc), ["a", "a", "c"]);
    }

    #[test]
    fn ground_then_the_kept_name_wins() {
        let names = ["n", "m", "vdd", "vss"];
        assert_eq!(kept(&["0 n"], &[], &names), ["0", "m", "vdd", "vss"]);
        assert_eq!(kept(&["n gnd"], &[], &names), ["0", "m", "vdd", "vss"]);
        assert_eq!(
            kept(&["n m", "m Ground"], &[], &names),
            ["0", "0", "vdd", "vss"]
        );
        // the kept name, `.global` or not (`connect3_global_first`,
        // `connect2_global_used`, `connect3_global_joins_group`,
        // `connect2_two_globals_used`)
        assert_eq!(
            kept(&["vdd n"], &["vdd"], &names),
            ["vdd", "m", "vdd", "vss"]
        );
        assert_eq!(kept(&["n vdd"], &["vdd"], &names), ["n", "m", "n", "vss"]);
        assert_eq!(
            kept(&["n m", "vdd n"], &["vdd"], &names),
            ["n", "n", "n", "vss"]
        );
        assert_eq!(
            kept(&["vdd vss"], &["vdd", "vss"], &names),
            ["n", "m", "vdd", "vdd"]
        );
        assert_eq!(
            kept(&["vss n", "vdd n"], &["vdd", "vss"], &names),
            ["vss", "m", "vss", "vss"]
        );
        assert_eq!(kept(&["vdd 0"], &["vdd"], &names), ["n", "m", "0", "vss"]);
    }

    #[test]
    fn ground_replaced_is_marked() {
        // decks `connect_ground_first`, `connect_ground_second`,
        // `connect3_ground_joins_group`, `connect3_ground_group_second`
        let lost = |stmts: &[&str]| {
            let (net, u) = union(stmts, &[]);
            u.unwrap()
                .ground_lost
                .iter()
                .map(|&(i, k)| (i, net.syms.name(crate::intern::Sym(k)).to_owned()))
                .collect::<Vec<_>>()
        };
        assert!(lost(&["0 n"]).is_empty());
        assert!(lost(&["0 a", "b a"]).is_empty());
        assert_eq!(lost(&["n 0"]), [(0, "n".to_owned())]);
        assert_eq!(lost(&["a b", "0 a"]), [(1, "a".to_owned())]);
        // once only
        assert_eq!(lost(&["a b", "0 a", "c 0"]), [(1, "a".to_owned())]);
    }
}
