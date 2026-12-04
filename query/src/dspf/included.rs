//! An included DSPF at the load: the read of the file for the parser
//! (module `read`: the text without its parasitic lines, and what is held
//! of each block), then [`attach_included`], which gives each block to the
//! definitions that hold it.

mod read;

pub(crate) use read::{IncludedRead, read_included};

use super::{
    Dspf, DspfBlocks, IncludedDspf, RcCounts,
    diags::{stray_diag, too_large_diag},
    format::{DefLine, DspfNet, Source},
    found_def,
};
use crate::{
    Netlist,
    model::{DefId, Diag, ROOT},
    names::{FxMap, FxSet},
    netkey::GROUND_KEY,
    paths::Flattened,
};
use read::IncludedBlock;
use std::sync::Arc;

/// The included DSPF files that the parser read (see [`read_included`]).
pub(crate) struct IncludedFiles {
    pub(crate) reads: Vec<IncludedFile>,
    /// By file (`ParsedId`): the definitions that its top-level lines were
    /// lowered into (one for each place that includes it).
    pub(crate) file_defs: Vec<Vec<DefId>>,
}

/// One included DSPF: its file (`ParsedId`) and what its read holds.
pub(crate) struct IncludedFile {
    pub(crate) file: usize,
    pub(crate) read: IncludedRead,
}

/// Attaches the blocks of the included DSPF files to the definitions that
/// hold them, and counts their parasitics by definition. Runs before the
/// hierarchy analysis, which counts the parasitics apart from the devices
/// (`Netlist::parasitic_counts`), and before any query, because it adds the
/// block names that the deck does not have to the names.
///
/// A block belongs to every definition that the lines of the file it is
/// in were lowered into: a file included in two definitions gives its
/// blocks, and counts its parasitics, to both. The phases, for each file:
/// its diagnostics, the definitions of its lines ([`DefsByLine`]), the
/// keys of the block nodes ([`held_block`]), the counts by definition, the
/// blocks grouped by definition ([`group_by_def`]), and one
/// [`IncludedDspf`] (with its [`Flattened`]) for each group.
pub(crate) fn attach_included(net: &mut Netlist, files: IncludedFiles) -> Vec<Diag> {
    let mut diags = Vec::new();
    if files.reads.is_empty() {
        return diags;
    }
    net.parasitic_counts = vec![RcCounts::default(); net.defs.len()];
    for IncludedFile { file: f, read } in files.reads {
        diags.extend(stray_diag(f, read.stray.count, read.stray.first_line));
        diags.extend(too_large_diag(f, read.blocks.iter().map(|b| &b.net)));
        let top = files.file_defs.get(f).map_or(&[][..], Vec::as_slice);
        let IncludedRead {
            source,
            blocks,
            defs: names,
            ..
        } = read;
        let source = Arc::new(source);
        let fallback = source
            .facts
            .subckt
            .as_deref()
            .and_then(|n| found_def(net, n))
            .unwrap_or(ROOT);
        let defs = DefsByLine::new(net, f, top, fallback);
        let blocks: Vec<HeldBlock> = blocks.into_iter().map(|b| held_block(net, b)).collect();
        for b in &blocks {
            for &d in defs.holders(b.def) {
                net.parasitic_counts[d.idx()].add(&b.net);
            }
        }
        for g in group_by_def(&defs, blocks) {
            // the levels of the parasitic lines of every block of the group
            let mut prefixes = FxSet::default();
            for p in g.def_lines.iter().filter_map(|l| names.get(l)) {
                prefixes.extend(p.prefixes.iter().cloned());
            }
            attach_group(net, f, &source, g, prefixes);
        }
    }
    diags
}

/// The definitions that the lines of one file were lowered into, by the
/// line of their `.SUBCKT` (built once for the file: a lookup is a hash).
struct DefsByLine {
    /// The definitions of its top-level lines, sorted.
    top: Vec<DefId>,
    /// By the line of a `.SUBCKT` of the file: its definitions (one for
    /// each place that includes the file), in order.
    subckt: FxMap<u32, Vec<DefId>>,
    /// The definition of a block whose lines are of none: that of the
    /// first `.SUBCKT` of the file, or the top level.
    fallback: DefId,
}

impl DefsByLine {
    /// The definitions of the lines of file `f`; `top`: those of its
    /// top-level lines; `fallback`: see [`DefsByLine::holders`].
    fn new(net: &Netlist, f: usize, top: &[DefId], fallback: DefId) -> Self {
        let mut subckt: FxMap<u32, Vec<DefId>> = FxMap::default();
        for (i, d) in net.defs.iter().enumerate() {
            if d.loc.file as usize == f {
                subckt.entry(d.loc.line).or_default().push(DefId(i as u32));
            }
        }
        let mut top = top.to_vec();
        top.sort_unstable();
        top.dedup();
        DefsByLine {
            top,
            subckt,
            fallback,
        }
    }

    /// The definitions that hold a block whose first parasitic line is in
    /// `at`: those of its lines, else (no parasitic line, or lines of no
    /// definition) the fallback. A block is attached to them and its
    /// parasitics are counted there.
    fn holders(&self, at: Option<DefLine>) -> &[DefId] {
        match self.of(at) {
            [] => std::slice::from_ref(&self.fallback),
            some => some,
        }
    }

    /// The definitions that the lines in `at` were lowered into (none for
    /// a block with no parasitic line).
    fn of(&self, at: Option<DefLine>) -> &[DefId] {
        match at {
            None => &[],
            Some(DefLine::TopLevel) => &self.top,
            Some(DefLine::Subckt(line)) => self.subckt.get(&line).map_or(&[], Vec::as_slice),
        }
    }
}

/// A block with the keys of its net and nodes.
struct HeldBlock {
    net: DspfNet,
    /// The definition of its first parasitic line.
    def: Option<DefLine>,
}

/// Block `b` with the keys of its net and of its nodes that the deck has.
/// The name of the block is interned: an internal net is often named only
/// on its `*|NET` line.
fn held_block(net: &mut Netlist, b: IncludedBlock) -> HeldBlock {
    let mut n = b.net;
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
    HeldBlock { net: n, def: b.def }
}

/// The blocks of one definition, from one file.
struct DefGroup {
    def: DefId,
    /// The definition lines of the parasitic lines of its blocks, each
    /// once (the names of those lines give the prefixes of
    /// `crate::paths::Flattened`). Few: the lines of the definition, and
    /// the top-level lines of the file when it is included there.
    def_lines: Vec<DefLine>,
    nets: Vec<DspfNet>,
}

/// The blocks grouped by definition, in the order of their first block: a
/// block goes to each of its holders ([`DefsByLine::holders`]).
fn group_by_def(defs: &DefsByLine, blocks: Vec<HeldBlock>) -> Vec<DefGroup> {
    let mut groups: Vec<DefGroup> = Vec::new();
    let mut by_def: FxMap<DefId, usize> = FxMap::default();
    for b in blocks {
        let def_line = b.def;
        let (last, others) = defs
            .holders(b.def)
            .split_last()
            .expect("one definition at least");
        for &def in others {
            add_to_group(&mut groups, &mut by_def, def, def_line, b.net.clone());
        }
        add_to_group(&mut groups, &mut by_def, *last, def_line, b.net);
    }
    groups
}

/// Adds block `n` (whose parasitic lines are in `def_line`) to the group
/// of `def`, a new one when it has none.
fn add_to_group(
    groups: &mut Vec<DefGroup>,
    by_def: &mut FxMap<DefId, usize>,
    def: DefId,
    def_line: Option<DefLine>,
    n: DspfNet,
) {
    let g = *by_def.entry(def).or_insert_with(|| {
        groups.push(DefGroup {
            def,
            def_lines: Vec::new(),
            nets: Vec::new(),
        });
        groups.len() - 1
    });
    let g = &mut groups[g];
    if let Some(l) = def_line
        && !g.def_lines.contains(&l)
    {
        g.def_lines.push(l);
    }
    g.nets.push(n);
}

/// Attaches group `g` of file `f`: its definition is flattened by the
/// file (`prefixes`: of the names of its parasitic lines), and gets the
/// blocks.
fn attach_group(
    net: &mut Netlist,
    f: usize,
    source: &Arc<Source>,
    g: DefGroup,
    prefixes: FxSet<Box<str>>,
) {
    let file = net.files[f].path.clone();
    if net.flattened(g.def).is_none() {
        net.flattened.push(Flattened::new(
            g.def,
            file.clone(),
            source.facts.chars.divider,
            prefixes,
        ));
    }
    let blocks = DspfBlocks::new(file, source.clone(), g.nets);
    net.dspf
        .push(Dspf::Included(IncludedDspf::new(blocks, g.def, f as u32)));
}
