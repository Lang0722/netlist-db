//! Which R and C lines of one `*|NET` block are its parasitics (the rule
//! is in the doc of [`crate::dspf`]): a union-find over the node names of
//! the block's resistors, for one block at a time.

use super::syntax::RcLetter;
use crate::names::{FxMap, FxSet};

/// Which nodes of a parasitic line are nodes of its block.
#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
pub(crate) enum Pin {
    First,
    Second,
    /// Both: a resistor.
    Both,
}

impl Pin {
    /// Node `k` of the line (from 0) is a node of the block.
    pub(crate) fn holds(self, k: usize) -> bool {
        match self {
            Pin::First => k == 0,
            Pin::Second => k == 1,
            Pin::Both => true,
        }
    }
}

/// An R or C line of a block, as the classification reads it: its letter
/// and its two nodes, in lowercase.
#[derive(Debug, Clone, Copy)]
pub(crate) struct RcNodes<'a> {
    pub(crate) letter: RcLetter,
    pub(crate) nodes: [&'a str; 2],
}

/// A union-find over node names.
#[derive(Default)]
struct UnionFind<'a> {
    id: FxMap<&'a str, usize>,
    parent: Vec<usize>,
}

impl<'a> UnionFind<'a> {
    /// The number of names.
    fn len(&self) -> usize {
        self.parent.len()
    }

    /// The id of `n`, a new set when it is new.
    fn slot(&mut self, n: &'a str) -> usize {
        let parent = &mut self.parent;
        *self.id.entry(n).or_insert_with(|| {
            parent.push(parent.len());
            parent.len() - 1
        })
    }

    /// The root of the set of `x` (with path halving).
    fn root(&mut self, mut x: usize) -> usize {
        let parent = &mut self.parent;
        while parent[x] != x {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        x
    }

    /// Joins the sets of `a` and `z`.
    fn union(&mut self, a: usize, z: usize) {
        let (ra, rz) = (self.root(a), self.root(z));
        self.parent[ra] = rz;
    }
}

/// The nodes of one block after [`classify`]: the record names and the
/// nodes that the block's resistors join to them.
pub(crate) struct BlockNodes<'a> {
    sets: UnionFind<'a>,
    /// By set: it holds a record name.
    inside: Vec<bool>,
}

impl BlockNodes<'_> {
    /// Node `n` (lowercase) is in a set that holds a record name.
    pub(crate) fn holds(&mut self, n: &str) -> bool {
        match self.sets.id.get(n) {
            Some(&i) => {
                let r = self.sets.root(i);
                self.inside[r]
            }
            None => false,
        }
    }
}

/// Picks the parasitics among the R and C lines `lines` (in line order) of
/// a block whose record names are `records` (lowercase, the net first): a
/// resistor is a parasitic when a chain of the block's resistors joins it
/// to a record name and it touches no other net (`nets`: the block names
/// of the file, the ports of its `.SUBCKT`, ground); a capacitor when a
/// node is a node of the block, or its first node is `<net><delim>…`. The
/// pin of each line goes to `pins` (`None`: a device), and the nodes of
/// the block are returned.
pub(crate) fn classify<'a>(
    records: &[&'a str],
    lines: &[RcNodes<'a>],
    nets: &FxSet<Box<str>>,
    delim: char,
    pins: &mut Vec<Option<Pin>>,
) -> BlockNodes<'a> {
    let own = records[0];
    let mut sets = UnionFind::default();
    for &n in records {
        sets.slot(n);
    }
    let named = sets.len();
    let mut r_first: Vec<Option<usize>> = Vec::new();
    for c in lines.iter().filter(|c| c.letter == RcLetter::R) {
        let [n0, n1] = c.nodes;
        if touches_other(c.nodes, own, nets) {
            r_first.push(None);
            continue;
        }
        let (a, z) = (sets.slot(n0), sets.slot(n1));
        sets.union(a, z);
        r_first.push(Some(a));
    }
    let mut inside = vec![false; sets.len()];
    for i in 0..named {
        let r = sets.root(i);
        inside[r] = true;
    }
    let mut block = BlockNodes { sets, inside };
    pins.clear();
    let mut rs = r_first.into_iter();
    for c in lines {
        let pin = if c.letter == RcLetter::R {
            match rs.next() {
                Some(Some(a)) => {
                    let r = block.sets.root(a);
                    block.inside[r].then_some(Pin::Both)
                }
                _ => None,
            }
        } else {
            let n0 = c.nodes[0];
            if block.holds(n0) || n0.strip_prefix(own).is_some_and(|r| r.starts_with(delim)) {
                Some(Pin::First)
            } else if block.holds(c.nodes[1]) {
                Some(Pin::Second)
            } else {
                None
            }
        };
        pins.push(pin);
    }
    block
}

/// A node of `nodes` is another net than `own` (`nets`: the block names of
/// the file, the ports of its `.SUBCKT`, ground; all lowercase).
fn touches_other(nodes: [&str; 2], own: &str, nets: &FxSet<Box<str>>) -> bool {
    nodes.iter().any(|&n| n != own && nets.contains(n))
}

/// The pin of an R or C line (`letter`, `nodes` in lowercase) of a block of
/// net `own` that is not held (over the limit), with no connectivity
/// check: a resistor that touches no other net, and every capacitor, are
/// parasitics.
pub(crate) fn unchecked_pin(
    letter: RcLetter,
    nodes: [&str; 2],
    own: &str,
    nets: &FxSet<Box<str>>,
) -> Option<Pin> {
    match letter {
        RcLetter::C => Some(Pin::First),
        RcLetter::R => (!touches_other(nodes, own, nets)).then_some(Pin::Both),
    }
}

#[cfg(test)]
mod tests {
    use super::{Pin, RcNodes, classify};
    use crate::{dspf::format::syntax::RcLetter, names::FxSet};

    fn rc(letter: char, a: &'static str, z: &'static str) -> RcNodes<'static> {
        RcNodes {
            letter: if letter == 'r' {
                RcLetter::R
            } else {
                RcLetter::C
            },
            nodes: [a, z],
        }
    }

    #[test]
    fn picks_parasitics_in_any_order() {
        // resistors in any order; a resistor to another net (`vdd`, a
        // port); a capacitor that touches no node of the block
        let nets: FxSet<Box<str>> = ["out", "vdd", "vss", "0"]
            .into_iter()
            .map(Box::from)
            .collect();
        let lines = [
            rc('r', "out:2", "out:3"),
            rc('r', "out:1", "out:2"),
            rc('r', "out", "out:1"),
            rc('r', "out:3", "m1:d"),
            rc('c', "out:2", "vss"),
            rc('c', "out:7", "vss"),
            rc('r', "out:3", "vdd"),
            rc('c', "m9:a", "m9:b"),
            rc('c', "vss", "out:1"),
        ];
        let mut pins = Vec::new();
        let mut nodes = classify(&["out", "m1:d"], &lines, &nets, ':', &mut pins);
        let both = Some(Pin::Both);
        assert_eq!(
            pins,
            [
                both,
                both,
                both,
                both,
                Some(Pin::First),
                Some(Pin::First),
                None,
                None,
                Some(Pin::Second)
            ]
        );
        assert!(nodes.holds("out:3") && nodes.holds("m1:d") && !nodes.holds("vdd"));
    }
}
