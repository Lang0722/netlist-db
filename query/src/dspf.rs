//! DSPF parasitic files (section "DSPF" of `golden/NOTES.md`): the life of
//! a DSPF from the load to a read of its lines again. The modules of this
//! tree point here; each holds one step.
//!
//! # Two ways in
//!
//! 1. Included (golden `dspf_included`): the DSPF is the deck, or a file of
//!    it, read as netlist text (HSPICE treats `*|` lines as comments). A
//!    file with a `*|DSPF` line in its first 50 lines is streamed by the
//!    loader, which gives the parser the file without the R and C lines of
//!    its `*|NET` blocks that are parasitics: they are not devices, and the
//!    model does not hold them (module `included`).
//! 2. `.option sim_dspf="[scope] file"` (golden `dspf_backannot`): the
//!    pre-layout netlist gives the nets, and only the `*|NET` blocks of the
//!    file are read, to give parasitics to the nets of the scope (module
//!    `back_annotated`). The scope is an instance name, also with the `X`
//!    of the name left out (`top` for `xtop`, kit `dspf_hier`:
//!    `hier_scope_x_dropped`), else a subckt name (every instance of it).
//!    No scope: the top level.
//!
//! The load holds each file as a [`Dspf`] of one of the two kinds
//! ([`IncludedDspf`], [`BackAnnotatedDspf`], over the [`DspfBlocks`] that
//! both have), built whole when its file is read.
//!
//! # The format, as the reader reads it (module `format`)
//!
//! The reader reads lines, not statements, decoded as the parser decodes a
//! file (`format::lines`, in chunks of whole lines, each a bounded size):
//! a `*|` record or an R/C value on a `+` or `*+` line is not read (the sum
//! of the values is then not given). A block starts at a `*|NET` line and
//! ends at the next `*|NET`, at `.ENDS`, at a `*` line with `Instance
//! Section`, or at an element line that is not R or C; one rule
//! (`format::edges`) says so for both passes. In a block, a resistor is a
//! parasitic when a chain of the block's resistors joins it to the net, or
//! to the first name of a `*|P`, `*|I` or `*|S` record, and it touches no
//! other net (another block, a port of the first `.SUBCKT` or `.MACRO`,
//! ground). A capacitor is one when one of its nodes is a node of the
//! block or its first node is `<net>:…` (`*|DELIMITER`). The other R and C
//! lines are devices (Warning `dspf_device_in_block`). The nodes of a block
//! are the net, the record names, both nodes of each parasitic resistor and
//! the block node of each parasitic capacitor; a block named for ground
//! (`gnd`) holds ground. A value is read as the parameter of the element
//! reads it: a number with its scale, not an expression. The header lines
//! `*|DIVIDER` (between the levels of a name, `/` when absent) and
//! `*|DELIMITER` (between an instance and a pin name, `:` when absent) are
//! read per file: the last one of each, wherever it is.
//!
//! # Two passes, one file
//!
//! A load reads a file twice. The first pass (`format::read_facts`) reads
//! the facts that every block is classified with: the names of the blocks,
//! the ports of the first definition (also on its `+` lines), the header
//! characters, and for an included file the words of its lines outside the
//! blocks. The second (`format::Scanner`) reads the blocks in order, each
//! held until it ends, classified, handed to a sink and dropped. The load
//! pairs the two by the index of a block (the names resolved in the first
//! pass, the blocks of the second), so both must read one file: the
//! [`format::Stamp`] (size and modification time) taken before the first
//! pass is checked after the second, and a file that changed is a read
//! error, not blocks paired with the wrong names. A stamp does not see a
//! rewrite of the same size within the resolution of the modification
//! time.
//!
//! The sink's contract (`format::Sink`): the lines come in file order,
//! the lines of a block before the block (a held block gives them when it
//! ends, a block past the limit as they come); a sink that reads the text
//! gets, for each line, whether the parser reads it (the rule of
//! `format::scanner`'s `ParserText`: every line but the parasitic lines
//! with their `+` lines and the comments and records after them, and
//! line 1). A scan stops at the end of the file, or after a given block, or
//! when the sink is done.
//!
//! # What the load holds
//!
//! Of each block, a [`format::DspfNet`]: its name and key, its totals, its
//! pins, the keys of the nodes of the deck that it holds, and where it
//! starts in the file. Of a file, its facts and its stamp. By definition,
//! the counts of the parasitics (`Netlist::parasitic_counts`) and the
//! levels that the file flattens (`crate::paths::Flattened`). A block
//! belongs to every definition that its lines were lowered into (a file
//! included in two definitions gives its blocks to both). Memory follows
//! the blocks, the `*|I` records and the devices, not the parasitic lines;
//! a block over `format::BLOCK_LIMIT` (256 MiB) is not held: its R and C
//! lines are counted without the connectivity check, and its records from
//! then on are counted and not read (Warning `dspf_block_too_large`), so
//! what one block holds is bounded by the limit, whatever it holds.
//!
//! # What is read again
//!
//! The answers that need the lines of a block read them again from the
//! file (module `reread`): the physical view of a net (its block, and the
//! parasitic lines of the definition on its nodes), a node that only
//! parasitic lines name (the first block that holds it), the text of a
//! definition from a DSPF (`subckt_text`), and the close names of a "not
//! found" answer. A parasitic element that a query names (module `element`)
//! is lowered then, as the load lowers a line, and kept for the life of the
//! netlist in the model (`crate::model`, module `on_demand`, which states
//! the invariants of that store, its locks and its bounds). Each read
//! checks the stamp: a file that changed since the load (or is gone) gives
//! `QueryError::SourceChanged`, one that cannot be read
//! `QueryError::SourceUnreadable`, and a block that the load did not hold
//! `QueryError::OverLimit`; the answers from what the load holds still
//! come.
//!
//! # Names below the scope of `.option sim_dspf`
//!
//! Module `back_annotated`. HSPICE P-2019.06 ran the decks of the kit
//! `scripts/hspice_kit/dspf_hier` (`golden/NOTES.md`, Findings, DSPF); what
//! no deck asks is in "Choices not probed", Hierarchical DSPF names:
//!
//! - A `*|NET` name that is a net of the scope's definition (a pin or a
//!   port) is that net, as written, even when it holds the divider (`a/b`
//!   written in the pre-layout netlist; not asked). Else, when it holds the
//!   divider, it is a path: instance names, then a net (`XB0/XI1/mid`),
//!   resolved from the scope through the `X` lines with the binding rule
//!   of the walk ([`crate::paths::PathsBelow`], each prefix once), in any
//!   letter case (`hier_one_level`, `hier_two_levels`, `hier_case`).
//!   A scope that is a definition binds as an instance of it that sees the
//!   definitions it is written inside. The block then belongs to (the
//!   instance path below the scope, the net of its definition), and
//!   matches that path below every instance of the scope.
//! - A net asked at a level that has no block of it gets the block of the
//!   net above that the ports of the instances on the path join it to (a
//!   net that crosses levels has one block, under its top-most name:
//!   `hier_net_from_above`), not through ground or a `.global` name (not
//!   asked; [`Netlist::parasitics_above`]); the answer names the block and
//!   its level (`Parasitics::dspf_net`, `dspf_scope`).
//! - Each `*|I` record (`(<inst><delimiter><pin> <inst> <pin> …)`) is
//!   resolved to an element below the scope: an instance path, then the
//!   element. A path with the element letter in front (`MXB0/XI0/MN1` for
//!   `XB0/XI0/MN1`, as an instance section writes a device) names no
//!   element: HSPICE does not drop the letter (`hier_device_letter`), and
//!   the diagnostic only says what the path would name without it. The
//!   pin is a terminal of a device by HSPICE's default `BA_TERMINAL` names
//!   (`back_annotated`, module `terminal`) or a port of an `X` line. A
//!   record whose path names no element (an instance or a device that is
//!   not there, or the letter form) stops the expansion of its block, as
//!   in HSPICE (`hier_missing_instance`, `hier_missing_device`,
//!   `flat_missing_device`, `hier_device_letter`): the net gets none of
//!   the R and C of the block, only the total capacitance of its `*|NET`
//!   line as one capacitor (`hier_lumpcap_ac`). The other records only
//!   report how the file fits the netlist.
//! - What does not resolve is reported by reason, one diagnostic per file
//!   and reason, with counts and the first names (module `diags`): a
//!   name with no divider that is no net (`dspf_net_unmatched`, as
//!   before), a path through an instance that is not there
//!   (`dspf_path_instance_missing`), a net that the instance does not have
//!   (`dspf_path_net_missing`), an element that is not there
//!   (`dspf_device_missing`), and a pin that names no terminal
//!   (`dspf_pin_unknown`).
//!
//! # The net of a node
//!
//! The net of a node in a definition with an included DSPF (its block,
//! and the blocks and nodes that `.connect` joins to it) is decided in
//! module `logical`, on top of the nets of the definition that
//! [`crate::netkey::DefNets`] gives; the queries and the lookup above a
//! level ask it, and the ports and `.global` names of a net, of
//! `DefNets` (a port is on the logical net that holds it:
//! `Netlist::ports_on_net`).

mod back_annotated;
mod diags;
mod element;
mod fit;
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
use diags::first_names;
use fit::{BlocksBelow, PinCounts};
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
            let mut caveat = format!(
                "the `*|NET {}` block is larger than the {} MiB that the loader holds for one block: its R and C lines were counted as parasitics without checking that they connect to the net (diagnostic `dspf_block_too_large`)",
                n.name,
                BLOCK_LIMIT >> 20
            );
            if n.records_past_limit > 0 {
                caveat.push_str(&past_limit_records(n.records_past_limit, 1));
            }
            caveats.push(caveat);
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

/// The clause of a caveat on the `n` records of `blocks` blocks that came
/// past the block limit (see `format::BlockBuf::records_past_limit`).
fn past_limit_records(n: u32, blocks: usize) -> String {
    let count = n as usize;
    format!(
        "; {n} of {} `*|P`, `*|I` and `*|S` records came past that size and {} counted, not read: the loader does not know the nodes that {}, and does not match {} to pins",
        plural(blocks, "its", "their"),
        plural(count, "was", "were"),
        plural(count, "it names", "they name"),
        plural(count, "it", "them"),
    )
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
    /// The net key of each node that more than one block holds: the
    /// indices of the blocks after the first, in order (few: the nodes of
    /// a block are its own; a node that `.connect` names leads to all its
    /// blocks, module `logical`).
    pub(crate) later_blocks: FxMap<u32, Vec<u32>>,
}

impl IncludedDspf {
    fn new(blocks: DspfBlocks, def: DefId, file_idx: u32) -> Self {
        let mut by_node: FxMap<u32, u32> = FxMap::default();
        let mut later_blocks: FxMap<u32, Vec<u32>> = FxMap::default();
        for (i, n) in blocks.nets.iter().enumerate() {
            for &k in &n.nodes {
                match by_node.entry(k) {
                    std::collections::hash_map::Entry::Vacant(e) => {
                        e.insert(i as u32);
                    }
                    std::collections::hash_map::Entry::Occupied(_) => {
                        later_blocks.entry(k).or_default().push(i as u32);
                    }
                }
            }
        }
        IncludedDspf {
            blocks,
            def,
            file_idx,
            by_node,
            later_blocks,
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
    /// The blocks that HSPICE does not expand, sorted: a `*|I` record of
    /// each names an element that is not there.
    not_expanded: Vec<u32>,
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
    /// The parasitics of block `i`, with the caveat of the rail nets: for
    /// a block that HSPICE does not expand, what it writes instead.
    fn parasitics(&self, i: u32) -> Parasitics {
        let mut p = self.blocks.parasitics(i);
        if self.fit.not_expanded.binary_search(&i).is_ok() {
            p = not_expanded(p, &self.blocks.nets[i as usize].name);
        }
        if !self.rail {
            p.caveats.push("the numbers are those of the file: in a DC-only deck HSPICE skips each net as a power rail net, and expands no parasitics, unless `.option sim_dspf_rail=on` is set (golden `dspf_backannot`); other analyses were not probed".to_owned());
        }
        p
    }
}

/// What HSPICE writes for the block `name` with parasitics `p` that it
/// does not expand, because a `*|I` record of it names an element that is
/// not there: none of its R and C, and the total capacitance of its
/// `*|NET` line as one capacitor (kit `scripts/hspice_kit/dspf_hier`:
/// `hier_missing_instance`, `hier_missing_device`, `flat_missing_device`,
/// and `hier_lumpcap_ac` for the capacitor).
fn not_expanded(p: Parasitics, name: &str) -> Parasitics {
    let caveat = format!(
        "HSPICE does not expand the `*|NET {name}` block of `{}`: a `*|I` record of it names an element that is not there (HSPICE: \"netlist missing instance\"; diagnostics `dspf_path_instance_missing`, `dspf_device_missing`). The net gets none of the R and C of the block, only the total capacitance of its `*|NET` line as one capacitor",
        p.file
    );
    Parasitics {
        r_count: 0,
        r_sum: Some(0.0),
        c_count: u64::from(p.total_cap.is_some()),
        c_sum: p.total_cap,
        caveats: vec![caveat],
        ..p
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
            nets_not_expanded: fit.map_or(0, |f| f.not_expanded.len()),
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

    /// The included DSPF of definition `def` (the first one in load
    /// order). The rule of a definition with more than one: the nets of
    /// the definition are those of its first DSPF (the block of a node,
    /// `by_node`, and what `.connect` joins: [`Netlist::logical_net`]; the
    /// line order of its pins; the levels that it flattens), and the reads
    /// of the parasitic lines read every DSPF of the definition (the
    /// parasitic pins of the physical view, a node or an element that only
    /// parasitic lines name: module `reread`), so a parasitic line of a
    /// later file on a node of the net is listed, and the block of a node
    /// is looked for in the first file only.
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
