//! DSPF parasitic files (section "DSPF" of `golden/NOTES.md`).
//!
//! A DSPF is SPICE text with structured `*|` comment lines. It arrives in
//! two ways:
//!
//! 1. Included (golden `dspf_included`): the DSPF is the deck, or a file of
//!    it, read as netlist text (HSPICE treats `*|` lines as comments). A
//!    file with a `*|DSPF` line in its first 50 lines is streamed by the
//!    loader (`crate::dspf_file`), which gives the parser the file without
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
//! the lines of a block read them again from the file (module `detail`):
//! the physical view of a net (its block, and the parasitic lines of the
//! definition on its nodes, a read of the blocks of the definition), a
//! node that only parasitic lines name (the first block that holds it),
//! a parasitic element by its name (module `kept`, which lowers the line
//! then), the text of a definition from a DSPF (`subckt_text`), and the
//! close names of a "not found" answer. A file that changed since the
//! load (its size or modification time) gives the error
//! `QueryError::SourceChanged`, not an answer from another file.
//!
//! The scanner (`crate::dspf_file`) reads lines, not statements: a `*|` record or an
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
//! Names below the scope of `.option sim_dspf` (module `below`; not probed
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
//!   default `BA_TERMINAL` names (module `terminal`) or a port of an `X`
//!   line. Records only report how the file fits the netlist.
//! - What does not resolve is reported by reason, one diagnostic per file
//!   and reason, with counts and the first names (module `fit_diags`): a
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

mod below;
mod detail;
mod fit_diags;
mod kept;
mod logical;
mod lookup;
mod terminal;

pub(crate) use lookup::ScopeLevel;

use crate::{
    DefLookup, Netlist,
    api::{DefParasitics, DspfFile, DspfPins, Level, Parasitics},
    dspf_file::{
        BLOCK_LIMIT, BlockLimit, Chars, DspfNet, IncludedRead, LineStart, ReadBlock, Scanner, Sink,
        Source, Stamp, read_facts,
    },
    flat::Flattened,
    model::{DefId, Diag, LocIdx, ROOT, Root},
    names::FxMap,
    netkey::GROUND_KEY,
    paths::{BindScope, Want, walk},
    show::plural,
};
pub(crate) use detail::{NodeFacts, ParasiticPin};

use below::{BlocksBelow, NameFit, PinCounts, Resolver};
use fit_diags::{FitPlace, fit_diags};
use std::{path::Path, sync::Arc};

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

/// The included DSPF files that the parser read (see
/// `crate::dspf_file::read_included`), by file (`ParsedId`).
pub(crate) struct IncludedFiles {
    pub(crate) reads: Vec<(usize, IncludedRead)>,
    /// By file: the definitions that its top-level lines were lowered
    /// into.
    pub(crate) file_defs: Vec<Vec<DefId>>,
}

/// Attaches the blocks of the included DSPF files to the definitions that
/// hold them, and counts their parasitics by definition. Runs before the
/// hierarchy analysis, which counts the parasitics apart from the devices
/// (`Netlist::parasitic_counts`), and before any query, because it adds the
/// block names that the deck does not have to the names.
pub(crate) fn attach_included(net: &mut Netlist, files: IncludedFiles) -> Vec<Diag> {
    let mut diags = Vec::new();
    if files.reads.is_empty() {
        return diags;
    }
    let mut def_at: FxMap<LocIdx, DefId> = FxMap::default();
    for (i, d) in net.defs.iter().enumerate().rev() {
        def_at.insert(d.loc, DefId(i as u32));
    }
    net.parasitic_counts = vec![[0; 2]; net.defs.len()];
    for (f, read) in files.reads {
        diags.extend(stray_diag(f, &read));
        diags.extend(too_large_diag(f, &read));
        let file = net.files[f].path.clone();
        let source = Arc::new(read.source);
        let fallback = source
            .facts
            .subckt
            .as_deref()
            .and_then(|n| found_def(net, n))
            .unwrap_or(ROOT);
        // the definitions of a `.SUBCKT` line of the file (0: of its
        // top-level lines), the first one for the blocks
        let defs_of = |line: u32| -> Vec<DefId> {
            if line == 0 {
                let mut v = files.file_defs.get(f).cloned().unwrap_or_default();
                v.sort_unstable();
                v.dedup();
                v
            } else {
                let mut v: Vec<DefId> = net
                    .defs
                    .iter()
                    .enumerate()
                    .filter(|(_, d)| {
                        d.loc
                            == LocIdx {
                                file: f as u32,
                                line,
                            }
                    })
                    .map(|(i, _)| DefId(i as u32))
                    .collect();
                if v.is_empty() {
                    v.extend(def_at.get(&LocIdx {
                        file: f as u32,
                        line,
                    }));
                }
                v
            }
        };
        let mut groups: Vec<(DefId, Vec<DspfNet>, usize, u32)> = Vec::new();
        for b in read.blocks {
            let mut n = b.net;
            let defs = if b.has_parasitic {
                defs_of(b.def_line)
            } else {
                Vec::new()
            };
            for &d in &defs {
                let c = &mut net.parasitic_counts[d.idx()];
                c[0] += n.r.count;
                c[1] += n.c.count;
            }
            // an internal net is often named only on its `*|NET` line
            let sym = net.syms.intern(&n.name);
            let k = net.net_key(sym);
            n.key = Some(k);
            n.nodes = b
                .node_names
                .iter()
                .filter_map(|name| net.syms.get(name).map(|s| net.net_key(s)))
                .collect();
            n.nodes.push(k);
            // ground maps to a block named for it only
            n.nodes.retain(|&x| x != GROUND_KEY || k == GROUND_KEY);
            n.nodes.sort_unstable();
            n.nodes.dedup();
            let def = defs.first().copied().unwrap_or(fallback);
            let longest = read.longest.get(&b.def_line).copied().unwrap_or(0);
            match groups.iter_mut().find(|g| g.0 == def) {
                Some(g) => {
                    g.1.push(n);
                    g.2 = g.2.max(longest);
                }
                None => groups.push((def, vec![n], longest, b.def_line)),
            }
        }
        for (def, nets, longest, def_line) in groups {
            if net.flattened(def).is_none() {
                let prefixes = read.prefixes.get(&def_line).cloned().unwrap_or_default();
                net.flattened.push(Flattened::new(
                    def,
                    file.clone(),
                    source.facts.chars.divider,
                    prefixes,
                ));
            }
            let mut d = Dspf::new(
                file.clone(),
                Mode::Included,
                None,
                Target::Def(def),
                source.clone(),
                nets,
            );
            d.longest = longest;
            d.file_idx = f as u32;
            net.dspf.push(d);
        }
    }
    diags
}

/// The warning of the R and C lines in the blocks of file `f` that are not
/// parasitics.
fn stray_diag(f: usize, read: &IncludedRead) -> Option<Diag> {
    let line = read.stray_line?;
    let n = read.stray;
    Some(Diag {
        level: Level::Warning,
        code: "dspf_device_in_block",
        message: format!(
            "{n} R or C line{} after a `*|NET` block of this DSPF {} not connect to the nodes of the block: {} read as {} of the netlist, not as parasitics (an instance section with no `* Instance Section` line before it)",
            plural(n, "", "s"),
            plural(n, "does", "do"),
            plural(n, "it is", "they are"),
            plural(n, "a device", "devices"),
        ),
        loc: Some(LocIdx {
            file: f as u32,
            line,
        }),
    })
}

/// The warning of the blocks of file `f` that were too large to hold.
fn too_large_diag(f: usize, read: &IncludedRead) -> Option<Diag> {
    let big: Vec<&DspfNet> = read
        .blocks
        .iter()
        .map(|b| &b.net)
        .filter(|n| n.unchecked)
        .collect();
    too_large(
        big.as_slice(),
        LocIdx {
            file: f as u32,
            line: big.first()?.at.line,
        },
    )
}

/// The warning of the blocks `big` (the first at `loc`), when there are
/// some.
fn too_large(big: &[&DspfNet], loc: LocIdx) -> Option<Diag> {
    let n = big.len();
    if n == 0 {
        return None;
    }
    let shown: Vec<String> = big
        .iter()
        .take(5)
        .map(|b| format!("`{}`", b.name))
        .collect();
    Some(Diag {
        level: Level::Warning,
        code: "dspf_block_too_large",
        message: format!(
            "{n} `*|NET` block{} of this DSPF {} larger than the {} MiB that the loader holds for one block ({}{}): {} R and C lines were counted as parasitics without checking that they connect to the net, so a device line in {} counts as a parasitic, and {} lines are not listed by the physical view",
            plural(n, "", "s"),
            plural(n, "is", "are"),
            BLOCK_LIMIT >> 20,
            shown.join(", "),
            if n > 5 { ", …" } else { "" },
            plural(n, "its", "their"),
            plural(n, "it", "them"),
            plural(n, "its", "their"),
        ),
        loc: Some(loc),
    })
}

/// Reads the files of `.option sim_dspf` (first run). Runs after the
/// hierarchy analysis: an instance scope is a walked path.
pub(crate) fn attach_sim_dspf(net: &mut Netlist) -> Vec<Diag> {
    let mut diags = Vec::new();
    let rail = sim_dspf_rail(net);
    for (text, loc) in sim_dspf_options(net) {
        let words: Vec<&str> = text.split_whitespace().collect();
        let (scope, file) = match words.as_slice() {
            [] => continue,
            [file] => (None, *file),
            [scope, file, ..] => (Some(*scope), *file),
        };
        let path = Path::new(&net.files[loc.file as usize].path)
            .parent()
            .unwrap_or(Path::new(""))
            .join(file);
        let missing = |diags: &mut Vec<Diag>| {
            diags.push(Diag {
                level: Level::Warning,
                code: "dspf_file_missing",
                message: format!(
                    "`.option sim_dspf` names `{file}`, which cannot be read (looked for `{}`): its parasitics are not given",
                    path.display()
                ),
                loc: Some(loc),
            });
        };
        let Ok(stamp) = Stamp::of(&path).and_then(|s| {
            std::fs::File::open(&path)?;
            Ok(s)
        }) else {
            missing(&mut diags);
            continue;
        };
        let Some(scoped) = sim_dspf_target(net, scope) else {
            diags.push(Diag {
                level: Level::Warning,
                code: "dspf_scope_unknown",
                message: format!(
                    "`.option sim_dspf` scope `{}` names no subckt and no instance (HSPICE: \"Wrong instance or subckt name\"): the parasitics of `{file}` are not given",
                    scope.unwrap_or("")
                ),
                loc: Some(loc),
            });
            continue;
        };
        let option = SimDspfOption { file, scope, loc };
        let mut found = Vec::new();
        match back_annotate(net, &option, scoped, &path, stamp, &mut found) {
            Ok(mut dspf) => {
                diags.append(&mut found);
                dspf.rail = rail;
                net.dspf.push(dspf);
            }
            Err(_) => missing(&mut diags),
        }
    }
    diags
}

/// One `.option sim_dspf`: the file and the scope as written, and its line.
struct SimDspfOption<'a> {
    file: &'a str,
    scope: Option<&'a str>,
    loc: LocIdx,
}

/// The sink of a back-annotated file: the blocks, with their `*|I`
/// records resolved as they come.
struct BackAnnotSink<'n> {
    resolver: Resolver<'n>,
    nets: Vec<DspfNet>,
}

impl Sink for BackAnnotSink<'_> {
    const TEXT: bool = false;

    fn block(&mut self, rb: ReadBlock<'_, '_>) {
        let b = rb.buf;
        let mut n = DspfNet {
            name: b.name.clone(),
            key: None,
            total_cap: b.total_cap,
            r: b.tally.r,
            c: b.tally.c,
            pins: b.pins,
            nodes: Vec::new(),
            index: b.index,
            at: b.start.unwrap_or(LineStart::FILE),
            unchecked: b.unchecked,
        };
        for (l, pin) in b.rc.iter().zip(rb.pins) {
            if pin.is_some() {
                let sum = if l.letter == 'r' { &mut n.r } else { &mut n.c };
                sum.add(l.value);
            }
        }
        for p in &b.inst_pins {
            let (instance, pin) = b.inst_pin(p);
            self.resolver.record(instance, pin);
        }
        self.nets.push(n);
    }
}

/// The back-annotated file at `path` (as the load found it: `stamp`) of
/// `option`, whose scope is `scoped`: reads its facts, matches each
/// `*|NET` name to a net of the scope (as written, else as a path below
/// the scope), then reads its blocks, matching each `*|I` record to a pin,
/// and adds the diagnostics of the names that do not fit to `diags`.
fn back_annotate(
    net: &Netlist,
    option: &SimDspfOption<'_>,
    scoped: Scoped,
    path: &Path,
    stamp: Stamp,
    diags: &mut Vec<Diag>,
) -> std::io::Result<Dspf> {
    let heads = read_facts(path, false)?;
    let chars = Chars {
        divider: heads.facts.chars.divider,
        delimiter: heads.facts.chars.delimiter,
    };
    let def = scoped.target.def();
    let mut resolver = Resolver::new(net, scoped.bind, chars);
    let keys: Vec<Option<u32>> = heads
        .names
        .iter()
        .map(|n| net.syms.get(n).map(|s| net.net_key(s)))
        .collect();
    for (b, (name, key)) in heads.names.iter().zip(&keys).enumerate() {
        resolver.block(b as u32, name, *key);
    }
    let source = Arc::new(Source {
        path: path.to_path_buf(),
        stamp,
        facts: heads.facts,
    });
    let mut lines = crate::dspf_file::Lines::open(path, LineStart::FILE)?;
    let sink = BackAnnotSink {
        resolver,
        nets: Vec::with_capacity(keys.len()),
    };
    let sink = Scanner::new(&source.facts, sink, BlockLimit(BLOCK_LIMIT)).run(&mut lines)?;
    let BackAnnotSink { resolver, mut nets } = sink;
    for (n, k) in nets.iter_mut().zip(keys) {
        n.key = k;
    }
    let fit: NameFit = resolver.finish();
    let unmatched: Vec<&str> = fit.unmatched.iter().map(String::as_str).collect();
    diags.extend(unmatched_diag(
        net,
        def,
        option.file,
        option.loc,
        &unmatched,
        nets.len(),
    ));
    let scope_name = net.def_display(def);
    diags.extend(fit_diags(
        &fit,
        &FitPlace {
            file: option.file,
            loc: option.loc,
            scope: &scope_name,
        },
    ));
    let big: Vec<&DspfNet> = nets.iter().filter(|n| n.unchecked).collect();
    diags.extend(too_large(big.as_slice(), option.loc));
    let mut dspf = Dspf::new(
        option.file.to_owned(),
        Mode::SimDspf,
        option.scope.map(str::to_owned),
        scoped.target,
        source,
        nets,
    );
    dspf.unmatched = fit.unmatched_blocks();
    dspf.pins = fit.pins;
    dspf.hierarchical = fit.hierarchical;
    dspf.below = fit.below;
    Ok(dspf)
}

/// `.option sim_dspf_rail=on` (the last one of the first run).
fn sim_dspf_rail(net: &Netlist) -> bool {
    net.options
        .iter()
        .rfind(|p| p.alter.is_none() && net.syms.name(p.name).eq_ignore_ascii_case("sim_dspf_rail"))
        .is_some_and(|p| {
            net.param_text(p).is_some_and(|t| {
                let t = t.trim().trim_matches(|c| c == '\'' || c == '"');
                ["on", "1", "yes", "true"]
                    .iter()
                    .any(|v| v.eq_ignore_ascii_case(t))
            }) || p.num.is_some_and(|x| x != 0.0)
        })
}

/// The text and the line of each `.option sim_dspf` of the first run.
fn sim_dspf_options(net: &Netlist) -> Vec<(String, LocIdx)> {
    net.options
        .iter()
        .filter(|p| p.alter.is_none() && net.syms.name(p.name).eq_ignore_ascii_case("sim_dspf"))
        .filter_map(|p| Some((net.param_text(p)?.into_owned(), p.loc)))
        .collect()
}

/// The scopes that the scope of a `.option sim_dspf` names: the root with
/// no scope, else a definition, else an instance path (`/` or `.` between
/// the names). `None`: it names neither.
fn sim_dspf_target(net: &Netlist, scope: Option<&str>) -> Option<Scoped> {
    let Some(s) = scope else {
        let root = match net.root {
            Root::Subckt(id) => id,
            _ => ROOT,
        };
        return Some(Scoped {
            target: Target::Instance(String::new(), root),
            bind: BindScope::of_definition(net, root),
        });
    };
    if let Some(d) = found_def(net, s) {
        return Some(Scoped {
            target: Target::Def(d),
            bind: BindScope::of_definition(net, d),
        });
    }
    let p = s.to_ascii_lowercase().replace('/', ".");
    let w = walk(net, &p, Want::Instance).ok()?;
    let end = w.end_instance()?;
    Some(Scoped {
        target: Target::Instance(w.path.clone(), end.def()),
        bind: end.scope.clone(),
    })
}

/// The scopes of a `.option sim_dspf`, and the instance that the `X` lines
/// below them bind in: the instance of an instance path, else an instance
/// of the definition that sees the definitions it is written inside.
struct Scoped {
    target: Target,
    bind: BindScope,
}

/// The warning of the blocks `unmatched` among the `blocks` of `file`
/// (named by the `.option sim_dspf` at `loc`), when there is one.
fn unmatched_diag(
    net: &Netlist,
    def: DefId,
    file: &str,
    loc: LocIdx,
    unmatched: &[&str],
    blocks: usize,
) -> Option<Diag> {
    if unmatched.is_empty() {
        return None;
    }
    let shown: Vec<String> = unmatched.iter().take(5).map(|n| format!("`{n}`")).collect();
    Some(Diag {
        level: Level::Warning,
        code: "dspf_net_unmatched",
        message: format!(
            "{} of the {blocks} `*|NET` blocks of `{file}` name no net of `{}` ({}{}): they give no parasitics (HSPICE: \"no match for net\")",
            unmatched.len(),
            net.def_display(def),
            shown.join(", "),
            if unmatched.len() > 5 { ", …" } else { "" }
        ),
        loc: Some(loc),
    })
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
