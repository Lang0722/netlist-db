//! The names of a back-annotated DSPF below its scope (`.option sim_dspf`):
//! each `*|NET` name that is no net of the scope's definition, and each
//! `*|I` record, resolved through the `X` lines of the scope with the
//! binding rule of the walk ([`PathsBelow`]), and the reasons of the names
//! that do not resolve ([`NameFit`]). The rules are in the doc of
//! [`crate::dspf`].

use super::terminal::{names as terminal_names, terminal};
use crate::dspf::fit::{LetterExample, NameFit, NameOf, Reason};
use crate::{
    Netlist,
    dspf::format::Chars,
    model::{DefId, ElemKind},
    netkey::NO_KEY,
    paths::{BelowElement, BelowMiss, BindScope, MissKind, PathsBelow, without_device_letter},
};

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
    /// written, in block `block` (index in the file) named `net`. A path
    /// that names no element marks the block as not expanded.
    pub(in crate::dspf) fn record(&mut self, block: u32, net: &str, inst: &str, pin: &str) {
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
                    self.fit.misses[reason.idx()].add(NameOf::Record, || {
                        format!("`{inst}` of `*|NET {net}` ({why})")
                    });
                    if self.fit.not_expanded.last() != Some(&block) {
                        self.fit.not_expanded.push(block);
                    }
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
        let read = without_device_letter(lower, self.chars.divider).filter(|_| miss.start == 0)?;
        self.tree.element(read).ok()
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
