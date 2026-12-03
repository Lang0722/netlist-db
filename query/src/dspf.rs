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
pub(crate) use included::{
    IncludedFile, IncludedFiles, IncludedRead, attach_included, read_included,
};
pub(crate) use logical::LogicalNet;
pub(crate) use lookup::ScopeLevel;
pub(crate) use reread::{NodeFacts, ParasiticPin};

use crate::{
    DefLookup, Netlist,
    api::{DefParasitics, DspfFile, DspfPins, Parasitics},
    model::{DefId, ROOT},
    names::FxMap,
    show::{instance_at, plural},
};
use back_annotated::{BlocksBelow, PinCounts};
use diags::first_names;
use format::{BLOCK_LIMIT, DspfNet, Source};
use std::sync::Arc;

/// The blocks of one DSPF file that the load holds: what both kinds of
/// [`Dspf`] have.
#[derive(Debug)]
pub(crate) struct DspfBlocks {
    /// The file, as the deck names it.
    pub(crate) file: String,
    /// The file, to read its blocks again.
    pub(crate) source: Arc<Source>,
    pub(crate) nets: Vec<DspfNet>,
    /// The net key of each block name: its index in `nets` (the first
    /// block of the name).
    pub(crate) by_name: FxMap<u32, u32>,
}

impl DspfBlocks {
    fn new(file: String, source: Arc<Source>, nets: Vec<DspfNet>) -> Self {
        let mut by_name = FxMap::default();
        for (i, n) in nets.iter().enumerate() {
            if let Some(k) = n.key {
                by_name.entry(k).or_insert(i as u32);
            }
        }
        DspfBlocks {
            file,
            source,
            nets,
            by_name,
        }
    }

    /// `*|DIVIDER`: between the levels of a name.
    pub(crate) fn divider(&self) -> char {
        self.source.facts.chars.divider
    }

    /// The numbers of its parasitic R and C.
    fn counts(&self) -> RcCounts {
        let mut c = RcCounts::default();
        for n in &self.nets {
            c.add(n);
        }
        c
    }

    /// The parasitics of block `i`, with the caveats of its numbers.
    fn parasitics(&self, i: u32) -> Parasitics {
        let n = &self.nets[i as usize];
        let mut caveats = Vec::new();
        let unread = n.r.unread + n.c.unread;
        if unread > 0 {
            let count = usize::try_from(unread).unwrap_or(usize::MAX);
            caveats.push(format!(
                "{unread} parasitic value{} of `{}` {} not read as a number (a parameter name, an expression, or a value on a `+` line): the sum of {} is not given",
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
}

/// The numbers of parasitic R and C (of a file, of a definition).
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub(crate) struct RcCounts {
    pub(crate) resistors: u64,
    pub(crate) capacitors: u64,
}

impl RcCounts {
    /// Adds the parasitics of block `n`.
    fn add(&mut self, n: &DspfNet) {
        self.resistors += n.r.count;
        self.capacitors += n.c.count;
    }
}

/// A DSPF that the deck includes, as the netlist of one definition: the
/// blocks of the definition there.
#[derive(Debug)]
pub(crate) struct IncludedDspf {
    pub(crate) blocks: DspfBlocks,
    pub(crate) def: DefId,
    /// Its index in `Netlist::files`.
    pub(crate) file_idx: u32,
    /// The net key of each node of a block that the deck has: its index in
    /// `blocks.nets` (the first block that names it).
    pub(crate) by_node: FxMap<u32, u32>,
}

impl IncludedDspf {
    fn new(blocks: DspfBlocks, def: DefId, file_idx: u32) -> Self {
        let mut by_node = FxMap::default();
        for (i, n) in blocks.nets.iter().enumerate() {
            for &k in &n.nodes {
                by_node.entry(k).or_insert(i as u32);
            }
        }
        IncludedDspf {
            blocks,
            def,
            file_idx,
            by_node,
        }
    }
}

/// The scopes whose nets get the parasitics of a back-annotated DSPF.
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

/// How the names of a back-annotated DSPF fit the netlist, for the
/// summary and the lookup below the scope.
#[derive(Debug, Default)]
struct FitSummary {
    /// The blocks that name no net of the target.
    unmatched: usize,
    /// The blocks that name a net below the scope.
    below: BlocksBelow,
    /// How the `*|I` records fit.
    pins: PinCounts,
    /// A name holds the divider.
    hierarchical: bool,
}

/// A DSPF of `.option sim_dspf`: its blocks give parasitics to the nets of
/// its scope.
#[derive(Debug)]
pub(crate) struct BackAnnotatedDspf {
    pub(crate) blocks: DspfBlocks,
    /// The scope of `.option sim_dspf`, as written.
    scope: Option<String>,
    target: Target,
    /// The deck sets `.option sim_dspf_rail=on`.
    rail: bool,
    fit: FitSummary,
}

impl BackAnnotatedDspf {
    /// The parasitics of block `i`, with the caveat of the rail nets.
    fn parasitics(&self, i: u32) -> Parasitics {
        let mut p = self.blocks.parasitics(i);
        if !self.rail {
            p.caveats.push("the numbers are those of the file: in a DC-only deck HSPICE skips each net as a power rail net, and expands no parasitics, unless `.option sim_dspf_rail=on` is set (golden `dspf_backannot`); other analyses were not probed".to_owned());
        }
        p
    }
}

/// One DSPF file, of one of the two kinds.
#[derive(Debug)]
pub(crate) enum Dspf {
    Included(IncludedDspf),
    BackAnnotated(BackAnnotatedDspf),
}

impl Dspf {
    /// Its blocks.
    pub(crate) fn blocks(&self) -> &DspfBlocks {
        match self {
            Dspf::Included(d) => &d.blocks,
            Dspf::BackAnnotated(d) => &d.blocks,
        }
    }

    /// Its blocks give parasitics to the scope `path` with definition
    /// `def`.
    fn matches(&self, path: &str, def: DefId) -> bool {
        match self {
            Dspf::Included(d) => d.def == def,
            Dspf::BackAnnotated(d) => d.target.matches(path, def),
        }
    }

    /// The parasitics of block `i`.
    fn parasitics(&self, i: u32) -> Parasitics {
        match self {
            Dspf::Included(d) => d.blocks.parasitics(i),
            Dspf::BackAnnotated(d) => d.parasitics(i),
        }
    }

    /// The row of the summary.
    fn summary_row(&self, net: &Netlist) -> DspfFile {
        let b = self.blocks();
        let counts = b.counts();
        let (mode, scope, def, fit) = match self {
            Dspf::Included(d) => ("included", None, d.def, None),
            Dspf::BackAnnotated(d) => ("sim_dspf", d.scope.clone(), d.target.def(), Some(&d.fit)),
        };
        DspfFile {
            file: b.file.clone(),
            mode: mode.to_owned(),
            scope,
            subckt: (def != ROOT).then(|| net.def_display(def)),
            nets: b.nets.len(),
            resistors: counts.resistors,
            capacitors: counts.capacitors,
            unmatched_nets: fit.map_or(0, |f| f.unmatched),
            nets_below: fit.map_or(0, |f| f.below.len()),
            instance_pins: fit.and_then(FitSummary::pins_fit),
        }
    }
}

impl FitSummary {
    /// How the `*|I` records fit the netlist, for the summary: given when
    /// a name holds the divider or a record does not resolve (so a flat
    /// file that fits has none).
    fn pins_fit(&self) -> Option<DspfPins> {
        let p = self.pins;
        (self.hierarchical || p.resolved < p.records).then_some(DspfPins {
            records: p.records,
            resolved: p.resolved,
            by_device_letter: p.by_letter,
        })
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
    /// The included DSPF files.
    fn included(&self) -> impl Iterator<Item = &IncludedDspf> {
        self.dspf.iter().filter_map(|d| match d {
            Dspf::Included(d) => Some(d),
            Dspf::BackAnnotated(_) => None,
        })
    }

    /// The `.option sim_dspf` files.
    fn back_annotated(&self) -> impl Iterator<Item = &BackAnnotatedDspf> {
        self.dspf.iter().filter_map(|d| match d {
            Dspf::BackAnnotated(d) => Some(d),
            Dspf::Included(_) => None,
        })
    }

    /// The DSPF files included in definition `def`, in load order.
    fn included_in(&self, def: DefId) -> impl Iterator<Item = &IncludedDspf> {
        self.included().filter(move |d| d.def == def)
    }

    /// The included DSPF of definition `def` (the first one).
    pub(crate) fn included_dspf(&self, def: DefId) -> Option<&IncludedDspf> {
        self.included_in(def).next()
    }

    /// The deck includes a DSPF.
    pub(crate) fn has_included_dspf(&self) -> bool {
        self.included().next().is_some()
    }

    /// By definition: it has an included DSPF ([`Netlist::included_dspf`]).
    pub(crate) fn included_dspf_defs(&self) -> Vec<bool> {
        let mut has = vec![false; self.defs.len()];
        for d in self.included() {
            has[d.def.idx()] = true;
        }
        has
    }

    /// The parasitics of net `key` (a logical net key) in the scope `path`
    /// with definition `def`.
    pub(crate) fn net_parasitics(&self, path: &str, def: DefId, key: u32) -> Option<Parasitics> {
        self.dspf
            .iter()
            .filter(|d| d.matches(path, def))
            .find_map(|d| d.blocks().by_name.get(&key).map(|&i| d.parasitics(i)))
    }

    /// The DSPF files, for [`crate::Summary::dspf`].
    pub(crate) fn dspf_files(&self) -> Vec<DspfFile> {
        self.dspf.iter().map(|d| d.summary_row(self)).collect()
    }

    /// The caveats of definition `def` for `subckt_info`: each
    /// back-annotated file whose names reach instances of `def` below its
    /// scope (by their paths).
    pub(crate) fn below_scope_caveats(&self, def: DefId) -> Vec<String> {
        let mut out = Vec::new();
        for d in self.back_annotated() {
            let reached = || d.fit.below.instances().iter().filter(|p| p.def == def);
            let count = reached().count();
            if count == 0 {
                continue;
            }
            let blocks: u32 = reached().map(|p| p.blocks).sum();
            let shown = first_names(reached().map(|p| format!("`{}`", p.path)), count);
            let scope = match &d.target {
                Target::Def(s) => format!("every instance of `{}`", self.def_display(*s)),
                Target::Instance(p, _) if p.is_empty() => instance_at(p),
                Target::Instance(p, _) => format!("the instance {}", instance_at(p)),
            };
            let name = self.def_display(def);
            out.push(format!(
                "`.option sim_dspf` file `{}` names {count} instance{} of `{name}` below {scope} ({shown}), and {blocks} `*|NET` block{} of {} own nets: `net_info` gives parasitics to {} only (a port net that is joined to a net above gets the block of that net), and an instance of `{name}` elsewhere has none (not probed in HSPICE); `parasitics` counts the included DSPF files only",
                d.blocks.file,
                plural(count, "", "s"),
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
        let counts = d.blocks.counts();
        Some(DefParasitics {
            nets: d.blocks.nets.len(),
            resistors: counts.resistors,
            capacitors: counts.capacitors,
        })
    }
}
