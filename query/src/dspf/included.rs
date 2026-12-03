//! An included DSPF at the load: the read of the file for the parser
//! (module `read`: the text without its parasitic lines, and what is held
//! of each block), then [`attach_included`], which gives each block to the
//! definition that holds it.

mod read;

pub(crate) use read::{IncludedRead, read_included};

use super::{
    Dspf, Mode, Target,
    diags::{stray_diag, too_large_diag},
    format::{DefLine, DspfNet},
    found_def,
};
use crate::{
    Netlist,
    model::{DefId, Diag, LocIdx, ROOT},
    names::FxMap,
    netkey::GROUND_KEY,
    paths::Flattened,
};
use std::sync::Arc;

/// The included DSPF files that the parser read (see
/// [`read_included`]), by file (`ParsedId`).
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
        let defs_of = |at: DefLine| -> Vec<DefId> {
            let DefLine::Subckt(line) = at else {
                let mut v = files.file_defs.get(f).cloned().unwrap_or_default();
                v.sort_unstable();
                v.dedup();
                return v;
            };
            {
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
        let mut groups: Vec<(DefId, Vec<DspfNet>, usize, DefLine)> = Vec::new();
        for b in read.blocks {
            let mut n = b.net;
            let defs = b.def.map(defs_of).unwrap_or_default();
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
            let def_line = b.def.unwrap_or(DefLine::TopLevel);
            let longest = read.defs.get(&def_line).map_or(0, |p| p.longest);
            match groups.iter_mut().find(|g| g.0 == def) {
                Some(g) => {
                    g.1.push(n);
                    g.2 = g.2.max(longest);
                }
                None => groups.push((def, vec![n], longest, def_line)),
            }
        }
        for (def, nets, longest, def_line) in groups {
            if net.flattened(def).is_none() {
                let prefixes = read
                    .defs
                    .get(&def_line)
                    .map(|p| p.prefixes.clone())
                    .unwrap_or_default();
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
