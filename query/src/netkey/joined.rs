//! The nets that the `.connect` statements of a definition join: the net
//! key that each joined node takes, and what each joined net holds.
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

use crate::{
    Netlist,
    intern::Sym,
    model::Def,
    names::{FxMap, FxSet},
    netkey::GROUND_KEY,
};

/// The joined nets of one definition (see the module doc).
#[derive(Debug, Default)]
pub(crate) struct Joined {
    /// The key of the joined net of each joined node whose own key is not
    /// the key of that net.
    to: FxMap<u32, u32>,
    /// The joined nets, by their key.
    nets: FxMap<u32, JoinedNet>,
}

/// One net that `.connect` statements join.
#[derive(Debug, Default)]
pub(crate) struct JoinedNet {
    /// The names of its nodes, each once (by key), in the order of the
    /// statements (`node1` before `node2`).
    pub(crate) nodes: Vec<Sym>,
    /// The statements that name its nodes: indexes into `Def::connects`,
    /// in document order.
    pub(crate) stmts: Vec<u32>,
    /// It holds two names that are one net at every level: two `.global`
    /// names, or one and a name of ground.
    pub(crate) conflict: bool,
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

impl Joined {
    /// The joined nets of definition `d` (in `net`): `None` when no
    /// first-run statement joins two nodes.
    pub(crate) fn of(net: &Netlist, d: &Def) -> Option<Joined> {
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
        let mut by_root: FxMap<u32, JoinedNet> = FxMap::default();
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
        let mut joined = Joined::default();
        for (root, mut jn) in by_root {
            let key = net_key_of(net, root, &mut jn);
            for &s in &jn.nodes {
                let k = net.net_key(s);
                if k != key {
                    joined.to.insert(k, key);
                }
            }
            joined.nets.insert(key, jn);
        }
        Some(joined)
    }

    /// The key of the joined net of a node with key `k` (`k` itself when no
    /// statement joins it to another node).
    #[inline]
    pub(crate) fn key(&self, k: u32) -> u32 {
        self.to.get(&k).copied().unwrap_or(k)
    }

    /// The joined net with key `key`, if a statement joins its nodes.
    pub(crate) fn net(&self, key: u32) -> Option<&JoinedNet> {
        self.nets.get(&key)
    }
}

/// The key of the joined net `jn`, whose kept node has the key `root`:
/// ground, else a `.global` name, else the kept node (see the module doc).
/// Marks `jn` when it holds two names that are one net at every level.
fn net_key_of(net: &Netlist, root: u32, jn: &mut JoinedNet) -> u32 {
    let keys: Vec<u32> = jn.nodes.iter().map(|&s| net.net_key(s)).collect();
    let ground = keys.contains(&GROUND_KEY);
    let globals: Vec<u32> = keys
        .iter()
        .copied()
        .filter(|&k| k != GROUND_KEY && net.globals.iter().any(|g| g.0 == k))
        .collect();
    jn.conflict = globals.len() + usize::from(ground) > 1;
    if ground {
        GROUND_KEY
    } else if globals.contains(&root) {
        root
    } else {
        globals.first().copied().unwrap_or(root)
    }
}

#[cfg(test)]
mod tests {
    use super::Joined;
    use crate::{
        Netlist,
        intern::{Interner, Sym},
        model::{ConnectDef, Def, LocIdx},
        netkey::GROUND_KEY,
    };

    /// The kept name of each of `names` after the statements `stmts`
    /// (`node1 node2`, a `+` before a statement of an `.alter` block), with
    /// the `.global` names `globals`.
    fn kept(stmts: &[&str], globals: &[&str], names: &[&str]) -> Vec<String> {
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
        let asked: Vec<Sym> = names.iter().map(|n| syms.intern(n)).collect();
        let mut net = Netlist::empty(syms);
        net.globals = globals.iter().map(|g| net.syms.get(g).unwrap()).collect();
        let j = Joined::of(&net, &d);
        asked
            .iter()
            .map(|&s| {
                let k = net.net_key(s);
                match j.as_ref().map_or(k, |j| j.key(k)) {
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
    }
}
