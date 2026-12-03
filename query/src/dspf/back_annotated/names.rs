//! The names of a back-annotated DSPF below its scope (`.option sim_dspf`):
//! each `*|NET` name that is no net of the scope's definition, and each
//! `*|I` record, resolved through the `X` lines of the scope with the
//! binding rule of the walk ([`PathsBelow`]), and the reasons of the names
//! that do not resolve ([`NameFit`]). The rules are in the doc of
//! [`crate::dspf`].

use super::terminal::{names as terminal_names, terminal};
use crate::dspf::diags::EXAMPLES;
use crate::{
    Netlist,
    dspf::format::Chars,
    model::{DefId, ElemKind},
    names::FxMap,
    netkey::NO_KEY,
    paths::{BelowElement, BelowMiss, BindScope, MissKind, PathsBelow},
};
use std::collections::hash_map::Entry;

/// An instance below the scope that a name of the file reaches.
#[derive(Debug)]
pub(in crate::dspf) struct PathBelow {
    /// Lowercase element names joined by `.`.
    pub(in crate::dspf) path: String,
    pub(in crate::dspf) def: DefId,
    /// The blocks of its nets.
    pub(in crate::dspf) blocks: u32,
}

/// The blocks of a back-annotated file that name a net below its scope,
/// and the instances there that its names reach.
#[derive(Debug, Default)]
pub(in crate::dspf) struct BlocksBelow {
    /// By id: the instances of [`PathsBelow`], in the order they were
    /// found (the scope is not here).
    pub(in crate::dspf) paths: Vec<PathBelow>,
    /// By path: its id.
    ids: FxMap<Box<str>, u32>,
    /// By (id, net key in its definition): the block.
    blocks: FxMap<(u32, u32), u32>,
}

impl BlocksBelow {
    /// The block of net `key` of the instance `path` below the scope.
    pub(in crate::dspf) fn block(&self, path: &str, key: u32) -> Option<u32> {
        let id = *self.ids.get(path)?;
        self.blocks.get(&(id, key)).copied()
    }

    /// The number of blocks.
    pub(in crate::dspf) fn len(&self) -> usize {
        self.blocks.len()
    }

    /// Block `b` names net `key` of instance `id` of [`PathsBelow`]. A
    /// second block of one net is not kept.
    fn add(&mut self, id: u32, key: u32, b: u32) {
        if let Entry::Vacant(v) = self.blocks.entry((id, key)) {
            v.insert(b);
        }
    }

    /// Takes the instances of `tree` (their ids are those of
    /// [`BlocksBelow::add`]) and counts their blocks.
    fn finish(&mut self, tree: &PathsBelow<'_>) {
        self.paths = (0..tree.len() as u32)
            .map(|id| {
                let level = tree.level(id);
                PathBelow {
                    path: level.path.clone(),
                    def: level.scope.def,
                    blocks: 0,
                }
            })
            .collect();
        for &(id, _) in self.blocks.keys() {
            self.paths[id as usize].blocks += 1;
        }
        // the scope (id 0) has no path below it
        self.ids = self.paths[1..]
            .iter()
            .zip(1..)
            .map(|(p, id)| (p.path.as_str().into(), id))
            .collect();
    }

    /// The instances below the scope (not the scope itself).
    pub(in crate::dspf) fn instances(&self) -> &[PathBelow] {
        self.paths.get(1..).unwrap_or(&[])
    }
}

/// Why a name of the file fits no part of the netlist, in the order of
/// the diagnostics.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(in crate::dspf) enum Reason {
    /// A name on the path is no instance below the scope.
    InstanceMissing,
    /// The instance has no net of the name (`*|NET`).
    NetMissing,
    /// The instance has no element of the name (`*|I`).
    DeviceMissing,
    /// The pin name names no terminal of the element (`*|I`).
    PinUnknown,
}

impl Reason {
    pub(in crate::dspf) const ALL: [Reason; 4] = [
        Reason::InstanceMissing,
        Reason::NetMissing,
        Reason::DeviceMissing,
        Reason::PinUnknown,
    ];

    fn idx(self) -> usize {
        self as usize
    }
}

/// The names of one reason: how many, and the first few as examples.
#[derive(Debug, Default)]
pub(in crate::dspf) struct Misses {
    /// `*|NET` blocks.
    pub(in crate::dspf) blocks: usize,
    /// `*|I` records.
    pub(in crate::dspf) records: usize,
    pub(in crate::dspf) examples: Vec<String>,
}

impl Misses {
    fn add(&mut self, of: NameOf, example: impl FnOnce() -> String) {
        if of == NameOf::Record {
            self.records += 1;
        } else {
            self.blocks += 1;
        }
        if self.examples.len() < EXAMPLES {
            self.examples.push(example());
        }
    }
}

/// How the `*|I` records of a file fit the netlist.
#[derive(Debug, Default, Clone, Copy, PartialEq, Eq)]
pub(in crate::dspf) struct PinCounts {
    pub(in crate::dspf) records: usize,
    pub(in crate::dspf) resolved: usize,
    /// Resolved without a letter in front of the path.
    pub(in crate::dspf) by_letter: usize,
}

/// A `*|I` path read without its first letter: as written, and as read.
#[derive(Debug, Clone, PartialEq, Eq)]
pub(in crate::dspf) struct LetterExample {
    pub(in crate::dspf) written: String,
    pub(in crate::dspf) read: String,
}

/// What a name of the file that does not resolve is.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum NameOf {
    /// The name of a `*|NET` block.
    Block,
    /// The instance path of a `*|I` record.
    Record,
}

/// How the names of a back-annotated file fit the netlist.
#[derive(Debug, Default)]
pub(in crate::dspf) struct NameFit {
    pub(in crate::dspf) below: BlocksBelow,
    /// The names of the blocks with no divider that name no net of the
    /// scope (diagnostic `dspf_net_unmatched`).
    pub(in crate::dspf) unmatched: Vec<String>,
    /// By [`Reason`].
    pub(in crate::dspf) misses: [Misses; 4],
    pub(in crate::dspf) pins: PinCounts,
    /// The first record read without its letter: as written, and as read.
    pub(in crate::dspf) letter_example: Option<LetterExample>,
    /// A `*|NET` or `*|I` name holds the divider.
    pub(in crate::dspf) hierarchical: bool,
}

impl NameFit {
    /// The blocks that give no parasitics.
    pub(in crate::dspf) fn unmatched_blocks(&self) -> usize {
        self.unmatched.len() + self.misses.iter().map(|m| m.blocks).sum::<usize>()
    }
}

/// The definition `def` has the net of the node with key `key` (before
/// `.connect`): a pin on it, or a port.
fn def_has_net(net: &Netlist, def: DefId, key: u32) -> bool {
    let nets = net.def_nets(def);
    let key = nets.joined(key);
    key != NO_KEY && (!nets.pins(key).is_empty() || nets.is_port(key))
}

/// Resolves the names of a back-annotated file below the instance of its
/// scope: every block first, in order ([`Resolver::block`]), then each
/// `*|I` record as the file is read ([`Resolver::record`]); only the
/// counts and the first names of each reason are kept.
pub(in crate::dspf) struct Resolver<'n> {
    net: &'n Netlist,
    /// The definition of the scope.
    def: DefId,
    tree: PathsBelow<'n>,
    chars: Chars,
    fit: NameFit,
}

impl<'n> Resolver<'n> {
    /// A resolver below the instance `scope` for a file with `chars`.
    pub(in crate::dspf) fn new(net: &'n Netlist, scope: BindScope, chars: Chars) -> Self {
        Resolver {
            net,
            def: scope.def,
            tree: PathsBelow::new(net, scope, chars.divider),
            chars,
            fit: NameFit::default(),
        }
    }

    /// What the names resolved to.
    pub(in crate::dspf) fn finish(self) -> NameFit {
        let Resolver { tree, mut fit, .. } = self;
        fit.below.finish(&tree);
        fit
    }

    /// Block `b` named `name`, whose net key is `key` when the deck has
    /// the name: nothing when it is a net of the scope, else a path below
    /// the scope.
    pub(in crate::dspf) fn block(&mut self, b: u32, name: &str, key: Option<u32>) {
        if key.is_some_and(|k| def_has_net(self.net, self.def, k)) {
            return;
        }
        let div = self.chars.divider;
        let Some((above, local)) = name
            .rsplit_once(div)
            .filter(|(a, l)| !a.is_empty() && !l.is_empty())
        else {
            self.fit.unmatched.push(name.to_owned());
            return;
        };
        self.fit.hierarchical = true;
        let lower = above.to_ascii_lowercase();
        let at = match self.tree.instance(&lower) {
            Ok(at) => at,
            Err(miss) => {
                let why = self.miss_text(above, miss);
                self.fit.misses[Reason::InstanceMissing.idx()]
                    .add(NameOf::Block, || format!("`{name}` ({why})"));
                return;
            }
        };
        let level = self.tree.level(at);
        let def = level.scope.def;
        let key = self.net.asked_key(local);
        if !def_has_net(self.net, def, key) {
            let place = self.place(at);
            self.fit.misses[Reason::NetMissing.idx()].add(NameOf::Block, || {
                format!("`{name}` (no net `{local}` in {place})")
            });
            return;
        }
        self.fit
            .below
            .add(at, self.net.def_nets(def).joined(key), b);
    }

    /// The `*|I` record of the pin `pin` of the instance path `inst`, as
    /// written.
    pub(in crate::dspf) fn record(&mut self, inst: &str, pin: &str) {
        self.fit.pins.records += 1;
        let div = self.chars.divider;
        self.fit.hierarchical |= inst.contains(div);
        let lower = inst.to_ascii_lowercase();
        let found = match self.tree.element(&lower) {
            Ok(found) => found,
            Err(miss) => match self.without_letter(&lower, miss) {
                Some(found) => {
                    self.fit.pins.by_letter += 1;
                    self.fit
                        .letter_example
                        .get_or_insert_with(|| LetterExample {
                            written: inst.to_owned(),
                            read: inst[1..].to_owned(),
                        });
                    found
                }
                None => {
                    let last = miss.end == lower.len();
                    let reason = if last {
                        Reason::DeviceMissing
                    } else {
                        Reason::InstanceMissing
                    };
                    let why = self.miss_text(inst, miss);
                    self.fit.misses[reason.idx()]
                        .add(NameOf::Record, || format!("`{inst}` ({why})"));
                    return;
                }
            },
        };
        match self.pin_problem(found, pin) {
            None => self.fit.pins.resolved += 1,
            Some(why) => {
                let d = self.chars.delimiter;
                self.fit.misses[Reason::PinUnknown.idx()]
                    .add(NameOf::Record, || format!("`{inst}{d}{pin}` ({why})"));
            }
        }
    }

    /// The element of the path `lower` read without its first letter, when
    /// the path fails at its first name, holds the divider, and its last
    /// name starts with that letter (`MXB0/XI0/MN1` for `XB0/XI0/MN1`, as an
    /// instance section writes a device below an `X` path).
    fn without_letter(&mut self, lower: &str, miss: BelowMiss) -> Option<BelowElement> {
        let div = self.chars.divider;
        let (_, last) = lower.rsplit_once(div)?;
        let letter = lower.chars().next()?;
        (miss.start == 0 && letter.is_ascii_alphabetic() && last.starts_with(letter))
            .then(|| self.tree.element(&lower[1..]).ok())
            .flatten()
    }

    /// Why pin `pin` of element `found` names no terminal, when it does
    /// not.
    fn pin_problem(&mut self, found: BelowElement, pin: &str) -> Option<String> {
        let net = self.net;
        let level = self.tree.level(found.at);
        let d = &net.defs[level.scope.def.idx()];
        let e = &d.elements[found.elem];
        if e.kind != ElemKind::Instance {
            let pins = d.element_pins(e).len();
            return terminal(e.kind, pins, pin).is_none().then(|| {
                format!(
                    "a {} with {pins} pins; default terminal names {}",
                    e.kind.name(),
                    terminal_names(e.kind)
                )
            });
        }
        let callee = e.callee.map_or("", |c| net.syms.name(c));
        match e.callee.and_then(|c| level.scope.bind(net, c)) {
            Some(t) => {
                let ports = &net.defs[t.idx()].ports;
                let numbered = pin
                    .parse::<usize>()
                    .is_ok_and(|n| n >= 1 && n <= ports.len());
                let named = ports
                    .iter()
                    .any(|&s| net.syms.name(s).eq_ignore_ascii_case(pin));
                (!named && !numbered)
                    .then(|| format!("subckt `{}` has no port `{pin}`", net.def_display(t)))
            }
            None => Some(format!(
                "it calls subckt `{callee}`, which has no visible definition on this path"
            )),
        }
    }

    /// Where instance `at` is: its definition, and its path below the
    /// scope.
    fn place(&self, at: u32) -> String {
        let level = self.tree.level(at);
        let def = self.net.def_display(level.scope.def);
        if level.path.is_empty() {
            format!("`{def}`")
        } else {
            format!("`{def}` at `{}`", level.path)
        }
    }

    /// Why the path `written` (as written) names no instance: `miss`.
    fn miss_text(&self, written: &str, miss: BelowMiss) -> String {
        let name = &written[miss.start..miss.end];
        let place = self.place(miss.at);
        let d = &self.net.defs[self.tree.level(miss.at).scope.def.idx()];
        match miss.why {
            MissKind::NoElement => format!("no `{name}` in {place}"),
            MissKind::NotInstance(i) => format!(
                "`{name}` in {place} is a {}, not an instance",
                d.elements[i].kind.name()
            ),
            MissKind::Unbound(i) => format!(
                "`{name}` in {place} calls subckt `{}`, which has no visible definition",
                d.elements[i].callee.map_or("", |c| self.net.syms.name(c))
            ),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::{BlocksBelow, EXAMPLES, Misses};

    #[test]
    fn blocks_below_keep_the_first() {
        let mut b = BlocksBelow::default();
        b.add(1, 7, 0);
        b.add(1, 7, 1);
        b.add(2, 7, 2);
        b.add(2, 8, 3);
        assert_eq!(b.len(), 3);
        assert_eq!(b.blocks[&(1, 7)], 0);
    }

    #[test]
    fn misses_cap_examples() {
        let mut m = Misses::default();
        for k in 0..9 {
            let of = if k % 2 == 0 {
                super::NameOf::Record
            } else {
                super::NameOf::Block
            };
            m.add(of, || k.to_string());
        }
        assert_eq!((m.records, m.blocks, m.examples.len()), (5, 4, EXAMPLES));
    }
}
