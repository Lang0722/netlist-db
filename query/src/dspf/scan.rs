//! The DSPF text scanner: the `*|NET` blocks of a file, and which R and C
//! lines of each block are its parasitics (the rules are in the doc of
//! [`crate::dspf`]). It reads text only; the caller maps the lines to the
//! elements of the deck.

use super::DspfNet;
use crate::{
    names::{FxMap, FxSet},
    netkey::GROUND as GROUND_NAMES,
};
use std::borrow::Cow;

/// A file is a DSPF when one of its first lines starts with `*|DSPF`.
const DETECT_LINES: usize = 50;

/// The net key of a node name that the deck has.
pub(super) type KeyOf<'a> = &'a dyn Fn(&str) -> Option<u32>;

/// What [`scan`] reads from one file.
#[derive(Debug, Default)]
pub(super) struct DspfScan {
    /// The name on the first `.SUBCKT` line.
    pub(super) subckt: Option<String>,
    pub(super) nets: Vec<DspfNet>,
    /// The parasitic R and C, in line order.
    pub(super) lines: Vec<ParasiticLine>,
    /// The R and C lines in a block that are not its parasitics (devices),
    /// and the first of them.
    pub(super) stray: usize,
    pub(super) stray_line: Option<u32>,
}

/// A parasitic R or C line of a [`DspfScan`].
#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
pub(super) struct ParasiticLine {
    /// The line in the file (from 1).
    pub(super) line: u32,
    /// The index of its block.
    pub(super) block: u32,
    /// The nodes of the line that are nodes of the block.
    pub(super) pin: Pin,
}

/// Which nodes of a parasitic line are nodes of its block.
#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
pub(super) enum Pin {
    First,
    Second,
    /// Both: a resistor.
    Both,
}

impl Pin {
    /// Node `k` of the line (from 0) is a node of the block.
    pub(super) fn holds(self, k: usize) -> bool {
        match self {
            Pin::First => k == 0,
            Pin::Second => k == 1,
            Pin::Both => true,
        }
    }
}

/// `text` has a `*|DSPF` line in its first [`DETECT_LINES`] lines.
pub(super) fn is_dspf(text: &str) -> bool {
    text.lines().take(DETECT_LINES).any(|l| {
        l.trim_start()
            .get(..6)
            .is_some_and(|h| h.eq_ignore_ascii_case("*|dspf"))
    })
}

/// The text before an inline `$` comment (a `$` at the start or after a
/// space).
fn before_comment(l: &str) -> &str {
    let b = l.as_bytes();
    match (0..b.len()).find(|&i| b[i] == b'$' && (i == 0 || b[i - 1].is_ascii_whitespace())) {
        Some(i) => &l[..i],
        None => l,
    }
}

/// The value of an R or C line (`R1 a b 10`, `R1 a b r=10`, `C1 a b '1f'`).
fn element_value(tokens: &[&str], letter: char) -> Option<f64> {
    let mut bare = None;
    for t in tokens.iter().skip(3) {
        match t.split_once('=') {
            Some((k, v))
                if k.len() == 1 && k.starts_with(|c: char| c.eq_ignore_ascii_case(&letter)) =>
            {
                return number(v);
            }
            Some(_) => {}
            None if bare.is_none() => bare = Some(*t),
            None => {}
        }
    }
    bare.and_then(number)
}

fn number(s: &str) -> Option<f64> {
    let s = s.trim_matches(|c| c == '\'' || c == '"');
    netlist_expr::scan_number(s).map(|(v, _)| v)
}

/// An R or C line of a block that can be a parasitic.
struct RcLine<'t> {
    line: u32,
    block: usize,
    /// `r` or `c`.
    letter: char,
    /// Its two nodes, lowercase.
    nodes: [Cow<'t, str>; 2],
    value: Option<f64>,
}

/// `s` in lowercase, borrowed when it is.
fn lower(s: &str) -> Cow<'_, str> {
    if s.bytes().any(|b| b.is_ascii_uppercase()) {
        Cow::Owned(s.to_ascii_lowercase())
    } else {
        Cow::Borrowed(s)
    }
}

/// `text` has `word` in it, in any letter case.
fn has(text: &str, word: &str) -> bool {
    text.as_bytes()
        .windows(word.len())
        .any(|w| w.eq_ignore_ascii_case(word.as_bytes()))
}

/// The state of [`scan`] between lines.
struct Scanner<'t, 'k> {
    out: DspfScan,
    key_of: Option<KeyOf<'k>>,
    /// The block that the lines are in.
    cur: Option<usize>,
    delim: char,
    /// The ports of the first `.SUBCKT` (lowercase).
    ports: Vec<String>,
    /// The node names of each block from its records (lowercase): the net
    /// first.
    named: Vec<Vec<String>>,
    lines: Vec<RcLine<'t>>,
}

/// Reads the `*|NET` blocks of `text`. With `key_of` (the net key of a
/// node name that the deck has), it also gives the nodes of each block
/// that the deck has. The caller adds the block keys.
pub(super) fn scan(text: &str, key_of: Option<KeyOf<'_>>) -> DspfScan {
    let mut s = Scanner {
        out: DspfScan::default(),
        key_of,
        cur: None,
        delim: ':',
        ports: Vec::new(),
        named: Vec::new(),
        lines: Vec::new(),
    };
    for (n, raw) in text.lines().enumerate() {
        let l = raw.trim_start();
        let Some(first) = l.chars().next() else {
            continue;
        };
        if let Some(rec) = l.strip_prefix("*|") {
            s.record(rec);
        } else if first == '*' {
            // StarRC and Calibre write `* Instance Section` before the
            // device lines, which can start with R or C
            if has(l, "instance section") {
                s.cur = None;
            }
        } else if first == '+' || first == '$' {
            // a continuation or a comment: not read
        } else if first == '.' {
            s.dot_line(l);
        } else {
            s.element_line(n as u32 + 1, l, first.to_ascii_lowercase());
        }
    }
    let Scanner {
        mut out,
        ports,
        named,
        delim,
        lines,
        ..
    } = s;
    classify(&mut out, &named, &ports, delim, &lines);
    out
}

impl<'t> Scanner<'t, '_> {
    /// A `*|` record (`rec` is after the `*|`): `*|NET` starts a block,
    /// `*|DELIMITER` sets the delimiter, and the `*|P`, `*|I` and `*|S`
    /// records of a block name its nodes.
    fn record(&mut self, rec: &str) {
        let end = rec
            .find(|c: char| c.is_whitespace() || c == '(')
            .unwrap_or(rec.len());
        let (kw, rest) = rec.split_at(end);
        if kw.eq_ignore_ascii_case("net") {
            let mut t = rest.split_whitespace();
            let Some(name) = t.next() else {
                return;
            };
            self.out.nets.push(DspfNet {
                name: name.to_owned(),
                total_cap: t.next().and_then(number),
                ..DspfNet::default()
            });
            self.named.push(vec![name.to_ascii_lowercase()]);
            self.cur = Some(self.out.nets.len() - 1);
        } else if kw.eq_ignore_ascii_case("delimiter") {
            self.delim = rest.trim().chars().next().unwrap_or(':');
        } else if let Some(b) = self.cur
            && ["p", "i", "s"].iter().any(|k| kw.eq_ignore_ascii_case(k))
        {
            let net = &mut self.out.nets[b];
            if !kw.eq_ignore_ascii_case("s") {
                net.pins += 1;
            }
            let node = rest
                .trim_start()
                .trim_start_matches('(')
                .split(|c: char| c.is_whitespace() || c == ')')
                .find(|s| !s.is_empty());
            if let Some(node) = node {
                self.named[b].push(node.to_ascii_lowercase());
                net.nodes.extend(self.key_of.and_then(|k| k(node)));
            }
        }
    }

    /// A `.` line: the first `.SUBCKT` gives the name and the ports; `.ENDS`
    /// ends a block.
    fn dot_line(&mut self, l: &str) {
        let mut tokens = l.split_whitespace();
        let word = tokens.next().unwrap_or("");
        if word.eq_ignore_ascii_case(".subckt") && self.out.subckt.is_none() {
            self.out.subckt = tokens.next().map(str::to_owned);
            self.ports = tokens
                .take_while(|t| !t.contains('='))
                .map(str::to_ascii_lowercase)
                .collect();
        } else if word.eq_ignore_ascii_case(".ends") || word.eq_ignore_ascii_case(".eom") {
            self.cur = None;
        }
    }

    /// An element line `l` (line `line`) whose type is `letter`: an R or C
    /// line of a block can be a parasitic; any other line ends the block
    /// (the instance section).
    fn element_line(&mut self, line: u32, l: &'t str, letter: char) {
        let Some(b) = self.cur.filter(|_| letter == 'r' || letter == 'c') else {
            self.cur = None;
            return;
        };
        let tokens: Vec<&str> = before_comment(l).split_whitespace().collect();
        if let [_, a, z, ..] = tokens.as_slice() {
            self.lines.push(RcLine {
                line,
                block: b,
                letter,
                nodes: [lower(a), lower(z)],
                value: element_value(&tokens, letter),
            });
        }
    }
}

/// A union-find over node names, cleared for each block.
#[derive(Default)]
struct UnionFind<'a> {
    id: FxMap<&'a str, usize>,
    parent: Vec<usize>,
}

impl<'a> UnionFind<'a> {
    fn clear(&mut self) {
        self.id.clear();
        self.parent.clear();
    }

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

    /// The id of `n`, when it has one.
    fn get(&self, n: &str) -> Option<usize> {
        self.id.get(n).copied()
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

/// The parasitics of one block at a time. Its containers are used again
/// for the next block.
struct Classifier<'a> {
    /// The names of nets: the blocks, the ports, ground.
    nets: FxSet<&'a str>,
    delim: char,
    /// The record names and the nodes of the resistors that touch no other
    /// net.
    sets: UnionFind<'a>,
    /// By set: it holds a record name.
    inside: Vec<bool>,
    /// The first node of each resistor in `sets` (`None`: the resistor
    /// touches another net).
    r_first: Vec<Option<usize>>,
    /// The pin of each line of the block (`None`: a device).
    pins: Vec<Option<Pin>>,
}

impl<'a> Classifier<'a> {
    /// The pin of each line of block `list` (in line order) whose record
    /// names are `records` (the net first).
    fn block(&mut self, records: &'a [String], list: &'a [RcLine<'a>]) -> &[Option<Pin>] {
        let own = records[0].as_str();
        let named = self.join_resistors(records, list, own);
        self.mark_inside(named);
        self.pins.clear();
        let mut rs = self.r_first.iter();
        for c in list {
            let pin = if c.letter == 'r' {
                match rs.next() {
                    Some(&Some(a)) if self.inside[self.sets.root(a)] => Some(Pin::Both),
                    _ => None,
                }
            } else {
                let n0 = c.nodes[0].as_ref();
                if in_block(&mut self.sets, &self.inside, n0)
                    || n0
                        .strip_prefix(own)
                        .is_some_and(|r| r.starts_with(self.delim))
                {
                    Some(Pin::First)
                } else if in_block(&mut self.sets, &self.inside, &c.nodes[1]) {
                    Some(Pin::Second)
                } else {
                    None
                }
            };
            self.pins.push(pin);
        }
        &self.pins
    }

    /// The sets of the block: the record names, joined by the resistors
    /// that touch no other net than `own`. Returns the number of record
    /// names (each once): their ids come first.
    fn join_resistors(
        &mut self,
        records: &'a [String],
        list: &'a [RcLine<'a>],
        own: &str,
    ) -> usize {
        self.sets.clear();
        self.r_first.clear();
        for n in records {
            self.sets.slot(n);
        }
        let named = self.sets.len();
        let other = |n: &str| n != own && self.nets.contains(n);
        for c in list.iter().filter(|c| c.letter == 'r') {
            let [n0, n1] = [c.nodes[0].as_ref(), c.nodes[1].as_ref()];
            if other(n0) || other(n1) {
                self.r_first.push(None);
                continue;
            }
            let (a, z) = (self.sets.slot(n0), self.sets.slot(n1));
            self.sets.union(a, z);
            self.r_first.push(Some(a));
        }
        named
    }

    /// Marks the sets that hold one of the names with the first `named`
    /// ids.
    fn mark_inside(&mut self, named: usize) {
        self.inside.clear();
        self.inside.resize(self.sets.len(), false);
        for i in 0..named {
            let r = self.sets.root(i);
            self.inside[r] = true;
        }
    }
}

/// Node `n` is in a set that holds a record name.
fn in_block(sets: &mut UnionFind<'_>, inside: &[bool], n: &str) -> bool {
    sets.get(n).is_some_and(|i| inside[sets.root(i)])
}

/// Picks the parasitics among the R and C lines of the blocks, in any
/// order of the lines. A resistor is a parasitic of its block when a chain
/// of the block's resistors joins it to a node of the block (the net, a
/// `*|P`, `*|I` or `*|S` node), and it touches no other net: another
/// block's net, a port of the `.SUBCKT` or ground. A capacitor is one when
/// a node is a node of the block (or its first node is `<net><delimiter>…`).
/// The other lines are devices (`stray`): an instance section with no
/// `* Instance Section` line before it.
fn classify(
    out: &mut DspfScan,
    named: &[Vec<String>],
    ports: &[String],
    delim: char,
    lines: &[RcLine<'_>],
) {
    let mut nets: FxSet<&str> = named.iter().map(|n| n[0].as_str()).collect();
    nets.extend(ports.iter().map(String::as_str));
    nets.extend(GROUND_NAMES);
    let mut blocks = Classifier {
        nets,
        delim,
        sets: UnionFind::default(),
        inside: Vec::new(),
        r_first: Vec::new(),
        pins: Vec::new(),
    };
    // the scan gives the lines in block order
    for list in lines.chunk_by(|a, z| a.block == z.block) {
        let b = list[0].block;
        let pins = blocks.block(&named[b], list);
        for (c, &pin) in list.iter().zip(pins) {
            let Some(pin) = pin else {
                out.stray += 1;
                out.stray_line.get_or_insert(c.line);
                continue;
            };
            out.lines.push(ParasiticLine {
                line: c.line,
                block: b as u32,
                pin,
            });
            out.nets[b].add_value(c.letter, c.value);
        }
    }
    out.lines.sort_unstable();
}

#[cfg(test)]
mod tests {
    use super::{ParasiticLine, Pin, is_dspf, scan};
    use crate::netkey::GROUND_KEY;

    fn line(line: u32, block: u32, pin: Pin) -> ParasiticLine {
        ParasiticLine { line, block, pin }
    }

    #[test]
    fn scan_blocks() {
        let text = "*|DSPF 1.0\n.SUBCKT inv A Y\n*|NET A 1.2e-15\n*|P (A I 0 0 0)\n*|I (M1:G M1 G I 1e-16 0 0)\n*|S (A:1 0 0)\nR1 A A:1 10 $ c\nC1 A:1 0 '1f'\nR2 A:1 M1:G r=5\n*|NET Y 1pf\nC2 Y 0 c=2f\nM1 Y M1:G 0 0 n\nR9 x y 1\n.ENDS\n";
        let names = ["a", "a:1", "m1:g", "y", "0"];
        let key_of = |n: &str| {
            names
                .iter()
                .position(|x| x.eq_ignore_ascii_case(n))
                .map(|i| if i == 4 { GROUND_KEY } else { i as u32 })
        };
        assert!(is_dspf(text));
        let s = scan(text, Some(&key_of));
        assert_eq!(s.subckt.as_deref(), Some("inv"));
        assert_eq!(s.nets.len(), 2);
        let a = &s.nets[0];
        assert_eq!((a.r_count, a.c_count, a.pins), (2, 1, 2));
        assert_eq!((a.r_sum, a.c_sum), (15.0, 1e-15));
        assert_eq!(a.total_cap, Some(1.2e-15));
        // the `*|P`, `*|I` and `*|S` nodes (the caller adds the net and
        // the nodes of the parasitics, from `lines`)
        assert_eq!(a.nodes, [0, 2, 1]);
        let y = &s.nets[1];
        assert_eq!((y.r_count, y.c_count, y.c_sum), (0, 1, 2e-15));
        assert_eq!(y.total_cap, Some(1e-12));
        // `R9` is after the instance section began: a device
        // R lines: both pins; `C1 A:1 0` and `C2 Y 0`: the first pin
        assert_eq!(
            s.lines,
            [
                line(7, 0, Pin::Both),
                line(8, 0, Pin::First),
                line(9, 0, Pin::Both),
                line(11, 1, Pin::First)
            ]
        );
        assert_eq!(s.stray, 0);
        assert!(!is_dspf("* deck\nr1 a b 1\n"));
    }

    #[test]
    fn scan_picks_parasitics() {
        // resistors in any order; an instance section with no marker that
        // starts with R and C devices; a resistor to another net
        let text = "*|DSPF 1.0\n.SUBCKT amp IN OUT VDD VSS\n*|NET OUT 1e-15\n*|P (OUT O 0 0 0)\n*|I (M1:D M1 D B 0 0 0)\nR3 OUT:2 OUT:3 1\nR2 OUT:1 OUT:2 2\nR1 OUT OUT:1 4\nR4 OUT:3 M1:D 8\nC1 OUT:2 VSS 1f\nC2 OUT:7 VSS 2f\nRX OUT:3 VDD 5\nCMIM0 M9:A M9:B 1p\nRPOLY0 VDD M1:D 10k\nM1 M1:D IN VSS VSS n\n.ENDS\n";
        let s = scan(text, None);
        let o = &s.nets[0];
        assert_eq!((o.r_count, o.r_sum, o.c_count), (4, 15.0, 2));
        assert!((o.c_sum - 3e-15).abs() < 1e-27, "{}", o.c_sum);
        assert_eq!(
            s.lines.iter().map(|l| l.line).collect::<Vec<_>>(),
            [6, 7, 8, 9, 10, 11]
        );
        // `RX` and `RPOLY0` touch `VDD`; `CMIM0` touches no node of `OUT`
        assert_eq!((s.stray, s.stray_line), (3, Some(12)));
        // a marker line ends the block
        let marked = text.replace("CMIM0", "* Instance Section\nCMIM0");
        assert_eq!(scan(&marked, None).stray, 1);
        // a value that is not a number
        let s = scan(
            &text.replace("R2 OUT:1 OUT:2 2", "R2 OUT:1 OUT:2 rpar"),
            None,
        );
        assert_eq!((s.nets[0].r_count, s.nets[0].r_unread), (4, 1));
    }
}
