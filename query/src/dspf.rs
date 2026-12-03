//! DSPF parasitic files (section "DSPF" of `golden/NOTES.md`).
//!
//! A DSPF is SPICE text with structured `*|` comment lines. It arrives in
//! two ways:
//!
//! 1. Included (golden `dspf_included`): the DSPF is the deck, or a file of
//!    it, read as netlist text (HSPICE treats `*|` lines as comments). A
//!    file with a `*|DSPF` line in its first 50 lines is streamed by the
//!    loader (module `format`), which gives the parser the file without
//!    the R and C lines of its `*|NET` blocks that are parasitics: they are
//!    not devices, and the model does not hold them. [`attach_included`]
//!    gives each block to the definition that holds it, and every node of
//!    a block that the deck has maps to the logical net of the block.
//! 2. `.option sim_dspf="[scope] file"` (golden `dspf_backannot`): the
//!    pre-layout netlist gives the nets, and only the `*|NET` blocks of the
//!    file are read, to give parasitics to the nets of the scope
//!    ([`attach_sim_dspf`]). The scope is a subckt name (every instance of
//!    it) or an instance name. No scope: the top level.
//!
//! What the load keeps of a file is one [`DspfNet`] per block (its totals,
//! its pins, the nodes of the deck that it holds, where it starts in the
//! file) and the facts of the file: memory follows the blocks, the `*|I`
//! records and the devices, not the parasitic lines. The answers that need
//! the lines of a block read them again from the file (module `reread`):
//! the physical view of a net (its block, and the parasitic lines of the
//! definition on its nodes, a read of the blocks of the definition), a
//! node that only parasitic lines name (the first block that holds it),
//! a parasitic element by its name (module `element`, which lowers the line
//! then), the text of a definition from a DSPF (`subckt_text`), and the
//! close names of a "not found" answer. A file that changed since the
//! load (its size or modification time) gives the error
//! `QueryError::SourceChanged`, not an answer from another file.
//!
//! The scanner (module `format`) reads lines, not statements: a `*|` record or an
//! R/C value on a `+` or `*+` line is not read (the sum of the values is
//! then not given). A block ends at the next `*|NET`, at `.ENDS`, at a `*`
//! line with `Instance Section`, or at an element line that is not R or C.
//! In a block, a resistor is a parasitic when a chain of the block's
//! resistors joins it to the net, or to the first name of a `*|P`, `*|I` or
//! `*|S` record, and it touches no other net (another block, a `.SUBCKT`
//! port, ground). A capacitor is one when one of its nodes is a node of the
//! block or its first node is `<net>:…` (`*|DELIMITER`). The other R and C
//! lines are devices (Warning `dspf_device_in_block`). The nodes of a block
//! are the net, the record names, both nodes of each parasitic resistor and
//! the block node of each parasitic capacitor; a block named for ground
//! (`gnd`) holds ground. The header lines `*|DIVIDER` (between the levels
//! of a name, `/` when absent) and `*|DELIMITER` (between an instance and a
//! pin name, `:` when absent) are read per file, wherever they are.
//!
//! Names below the scope of `.option sim_dspf` (module `back_annotated`; not probed
//! in HSPICE, see `golden/NOTES.md`, "Choices not probed"):
//!
//! - A `*|NET` name that is a net of the scope's definition (a pin or a
//!   port) is that net, as written, even when it holds the divider (`a/b`
//!   written in the pre-layout netlist). Else, when it holds the divider,
//!   it is a path: instance names, then a net (`XB0/XI1/mid`), resolved
//!   from the scope through the `X` lines with the binding rule of the walk
//!   ([`crate::paths::PathsBelow`], each prefix once), in any letter case.
//!   A scope that is a definition binds as an instance of it that sees the
//!   definitions it is written inside. The block then belongs to (the
//!   instance path below the scope, the net of its definition), and
//!   matches that path below every instance of the scope.
//! - A net asked at a level that has no block of it gets the block of the
//!   net above that the ports of the instances on the path join it to (a
//!   net that crosses levels has one block, under its top-most name:
//!   StarRC's convention, assumed), not through ground or a `.global`
//!   name ([`Netlist::parasitics_above`]); the answer names the block and
//!   its level (`Parasitics::dspf_net`, `dspf_scope`).
//! - Each `*|I` record (`(<inst><delimiter><pin> <inst> <pin> …)`) is
//!   resolved to an element below the scope: an instance path, then the
//!   element; when the path fails at its first name, holds the divider and
//!   its last name starts with the same letter, it is read again without
//!   that letter (`MXB0/XI0/MN1` for `XB0/XI0/MN1`, as an instance section
//!   writes a device). The pin is a terminal of a device by HSPICE's
//!   default `BA_TERMINAL` names (`back_annotated`, module `terminal`) or a port of an `X`
//!   line. Records only report how the file fits the netlist.
//! - What does not resolve is reported by reason, one diagnostic per file
//!   and reason, with counts and the first names (module `diags`): a
//!   name with no divider that is no net (`dspf_net_unmatched`, as
//!   before), a path through an instance that is not there
//!   (`dspf_path_instance_missing`), a net that the instance does not have
//!   (`dspf_path_net_missing`), an element that is not there
//!   (`dspf_device_missing`), a pin that names no terminal
//!   (`dspf_pin_unknown`), and the records read without their letter
//!   (Info `dspf_device_letter`).
//!
//! The net of a node in a definition with an included DSPF (its block,
//! and the blocks and nodes that `.connect` joins to it) is decided in
//! module `logical`, on top of the nets of the definition that
//! [`crate::netkey::DefNets`] gives; the queries and the lookup above a
//! level ask it, and the ports and `.global` names of a net, of
//! `DefNets`.

mod back_annotated;
mod diags;
mod element;
pub(crate) mod format;
mod included;
mod logical;
mod lookup;
mod reread;

pub(crate) use back_annotated::attach_sim_dspf;
pub(crate) use format::is_dspf_file;
pub(crate) use included::{IncludedFiles, IncludedRead, attach_included, read_included};
pub(crate) use lookup::ScopeLevel;
pub(crate) use reread::{NodeFacts, ParasiticPin};

use crate::{
    DefLookup, Netlist,
    api::{DefParasitics, DspfFile, DspfPins, Parasitics},
    model::{DefId, ROOT},
    names::FxMap,
    show::plural,
};
use back_annotated::{BlocksBelow, PinCounts};
use format::{BLOCK_LIMIT, DspfNet, Source};
use std::sync::Arc;

/// How a DSPF arrives.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Mode {
    /// The file is read as netlist text.
    Included,
    /// `.option sim_dspf`: only its `*|NET` blocks are read.
    SimDspf,
}

/// The scopes whose nets get the parasitics of one DSPF.
#[derive(Debug, Clone, PartialEq, Eq)]
enum Target {
    /// Every instance of the definition.
    Def(DefId),
    /// One instance path (lowercase; `""`: the root), and its definition.
    Instance(String, DefId),
}

impl Target {
    fn def(&self) -> DefId {
        match self {
            Target::Def(d) | Target::Instance(_, d) => *d,
        }
    }

    /// The scope `path` with definition `def` is one of the target.
    fn matches(&self, path: &str, def: DefId) -> bool {
        match self {
            Target::Def(d) => *d == def,
            Target::Instance(p, _) => p == path,
        }
    }
}

/// One DSPF file, for one definition: its blocks there.
#[derive(Debug)]
pub(crate) struct Dspf {
    /// The file, as the deck names it.
    pub(crate) file: String,
    mode: Mode,
    /// The scope of `.option sim_dspf`, as written.
    scope: Option<String>,
    target: Target,
    /// The file, to read its blocks again, and its index in
    /// `Netlist::files` ([`Mode::Included`]).
    pub(crate) source: Arc<Source>,
    pub(crate) file_idx: u32,
    pub(crate) nets: Vec<DspfNet>,
    /// The net key of each block name: its index in `nets`.
    pub(crate) by_name: FxMap<u32, u32>,
    /// [`Mode::Included`]: the net key of each node of a block that the
    /// deck has: its index in `nets` (the first block that names it).
    pub(crate) by_node: FxMap<u32, u32>,
    /// The blocks that name no net of the target.
    unmatched: usize,
    /// [`Mode::SimDspf`]: the deck sets `.option sim_dspf_rail=on`.
    rail: bool,
    /// `*|DIVIDER`: between the levels of a name.
    pub(crate) divider: char,
    /// [`Mode::SimDspf`]: the blocks that name a net below the scope.
    below: BlocksBelow,
    /// [`Mode::SimDspf`]: how the `*|I` records fit, and whether a name
    /// holds the divider.
    pins: PinCounts,
    hierarchical: bool,
    /// [`Mode::Included`]: the length of the longest parasitic element
    /// name of its blocks.
    pub(crate) longest: usize,
}

impl Dspf {
    fn new(
        file: String,
        mode: Mode,
        scope: Option<String>,
        target: Target,
        source: Arc<Source>,
        nets: Vec<DspfNet>,
    ) -> Self {
        let mut by_name = FxMap::default();
        let mut by_node = FxMap::default();
        for (i, n) in nets.iter().enumerate() {
            if let Some(k) = n.key {
                by_name.entry(k).or_insert(i as u32);
            }
            if mode == Mode::Included {
                for &k in &n.nodes {
                    by_node.entry(k).or_insert(i as u32);
                }
            }
        }
        let divider = source.facts.chars.divider;
        Dspf {
            file,
            mode,
            scope,
            target,
            source,
            file_idx: 0,
            nets,
            by_name,
            by_node,
            unmatched: 0,
            rail: false,
            divider,
            below: BlocksBelow::default(),
            pins: PinCounts::default(),
            hierarchical: false,
            longest: 0,
        }
    }

    /// The parasitics of block `i`.
    fn parasitics(&self, i: u32) -> Parasitics {
        let n = &self.nets[i as usize];
        let mut caveats = Vec::new();
        let unread = n.r.unread + n.c.unread;
        if unread > 0 {
            let count = usize::try_from(unread).unwrap_or(usize::MAX);
            caveats.push(format!(
                "{unread} parasitic value{} of `{}` {} not read as a number (a parameter name, or a value on a `+` line): the sum of {} is not given",
                plural(count, "", "s"),
                n.name,
                plural(count, "was", "were"),
                match (n.r.unread > 0, n.c.unread > 0) {
                    (true, true) => "the resistors and of the capacitors",
                    (true, false) => "the resistors",
                    _ => "the capacitors",
                }
            ));
        }
        if n.unchecked {
            caveats.push(format!(
                "the `*|NET {}` block is larger than the {} MiB that the loader holds for one block: its R and C lines were counted as parasitics without checking that they connect to the net (diagnostic `dspf_block_too_large`)",
                n.name,
                BLOCK_LIMIT >> 20
            ));
        }
        if self.mode == Mode::SimDspf && !self.rail {
            caveats.push("the numbers are those of the file: in a DC-only deck HSPICE skips each net as a power rail net, and expands no parasitics, unless `.option sim_dspf_rail=on` is set (golden `dspf_backannot`); other analyses were not probed".to_owned());
        }
        Parasitics {
            file: self.file.clone(),
            total_cap: n.total_cap,
            r_count: n.r.count,
            r_sum: (n.r.unread == 0).then_some(n.r.sum),
            c_count: n.c.count,
            c_sum: (n.c.unread == 0).then_some(n.c.sum),
            pins: n.pins,
            caveats,
            dspf_net: None,
            dspf_scope: None,
        }
    }

    /// How the `*|I` records fit the netlist, for the summary: given when
    /// a name holds the divider or a record does not resolve (so a flat
    /// file that fits has none).
    fn pins_fit(&self) -> Option<DspfPins> {
        let p = self.pins;
        (self.mode == Mode::SimDspf && (self.hierarchical || p.resolved < p.records)).then_some(
            DspfPins {
                records: p.records,
                resolved: p.resolved,
                by_device_letter: p.by_letter,
            },
        )
    }

    /// The file is included in the netlist (not `.option sim_dspf`).
    pub(crate) fn is_included(&self) -> bool {
        self.mode == Mode::Included
    }

    /// The numbers of its parasitic R and C.
    fn counts(&self) -> (u64, u64) {
        (
            self.nets.iter().map(|n| n.r.count).sum(),
            self.nets.iter().map(|n| n.c.count).sum(),
        )
    }
}

/// The definition that `name` names (the rule of `Netlist::find_def`).
fn found_def(net: &Netlist, name: &str) -> Option<DefId> {
    match net.find_def(name) {
        DefLookup::Found(id) => Some(id),
        _ => None,
    }
}

impl Netlist {
    /// The included DSPF of definition `def` (the first one).
    pub(crate) fn included_dspf(&self, def: DefId) -> Option<&Dspf> {
        self.dspf
            .iter()
            .find(|d| d.mode == Mode::Included && d.target == Target::Def(def))
    }

    /// By definition: it has an included DSPF ([`Netlist::included_dspf`]).
    pub(crate) fn included_dspf_defs(&self) -> Vec<bool> {
        let mut has = vec![false; self.defs.len()];
        for d in self.dspf.iter().filter(|d| d.mode == Mode::Included) {
            if let Target::Def(def) = d.target {
                has[def.idx()] = true;
            }
        }
        has
    }

    /// The parasitics of net `key` (a logical net key) in the scope `path`
    /// with definition `def`.
    pub(crate) fn net_parasitics(&self, path: &str, def: DefId, key: u32) -> Option<Parasitics> {
        self.dspf
            .iter()
            .filter(|d| d.target.matches(path, def))
            .find_map(|d| d.by_name.get(&key).map(|&i| d.parasitics(i)))
    }

    /// The DSPF files, for [`crate::Summary::dspf`].
    pub(crate) fn dspf_files(&self) -> Vec<DspfFile> {
        self.dspf
            .iter()
            .map(|d| {
                let def = d.target.def();
                DspfFile {
                    file: d.file.clone(),
                    mode: match d.mode {
                        Mode::Included => "included",
                        Mode::SimDspf => "sim_dspf",
                    }
                    .to_owned(),
                    scope: d.scope.clone(),
                    subckt: (def != ROOT).then(|| self.def_display(def)),
                    nets: d.nets.len(),
                    resistors: d.counts().0,
                    capacitors: d.counts().1,
                    unmatched_nets: d.unmatched,
                    nets_below: d.below.len(),
                    instance_pins: d.pins_fit(),
                }
            })
            .collect()
    }

    /// The caveats of definition `def` for `subckt_info`: each
    /// back-annotated file whose names reach instances of `def` below its
    /// scope (by their paths).
    pub(crate) fn below_scope_caveats(&self, def: DefId) -> Vec<String> {
        let mut out = Vec::new();
        for d in self.dspf.iter().filter(|d| d.mode == Mode::SimDspf) {
            let reached = || d.below.instances().iter().filter(|p| p.def == def);
            let count = reached().count();
            if count == 0 {
                continue;
            }
            let blocks: u32 = reached().map(|p| p.blocks).sum();
            let shown: Vec<String> = reached().take(5).map(|p| format!("`{}`", p.path)).collect();
            let scope = match &d.target {
                Target::Def(s) => format!("every instance of `{}`", self.def_display(*s)),
                Target::Instance(p, _) if p.is_empty() => "the top level".to_owned(),
                Target::Instance(p, _) => format!("the instance `{p}`"),
            };
            let name = self.def_display(def);
            out.push(format!(
                "`.option sim_dspf` file `{}` names {count} instance{} of `{name}` below {scope} ({}{}), and {blocks} `*|NET` block{} of {} own nets: `net_info` gives parasitics to {} only (a port net that is joined to a net above gets the block of that net), and an instance of `{name}` elsewhere has none (not probed in HSPICE); `parasitics` counts the included DSPF files only",
                d.file,
                plural(count, "", "s"),
                shown.join(", "),
                if count > 5 { ", …" } else { "" },
                plural(blocks as usize, "", "s"),
                plural(count, "its", "their"),
                plural(count, "that instance", "those instances"),
            ));
        }
        out
    }

    /// The included DSPF parasitics of definition `def`.
    pub(crate) fn def_parasitics(&self, def: DefId) -> Option<DefParasitics> {
        let d = self.included_dspf(def)?;
        let (resistors, capacitors) = d.counts();
        Some(DefParasitics {
            nets: d.nets.len(),
            resistors,
            capacitors,
        })
    }
}
