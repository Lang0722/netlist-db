//! A DSPF of `.option sim_dspf` at the load ([`attach_sim_dspf`]): the
//! names of its blocks matched to the nets of the scope (module `names`
//! for the names below the scope, module `terminal` for the pins of its
//! `*|I` records), then its blocks read.

mod names;
mod terminal;

use super::{
    BackAnnotatedDspf, Dspf, DspfBlocks, FitSummary, Target,
    diags::{
        FitPlace, file_missing, fit_diags, read_failed, scope_unknown, too_large, unmatched_diag,
    },
    format::{
        Ahead, BlockLimit, DspfNet, LineStart, Lines, ReadBlock, ReadError, Scanner, Sink, Source,
        Stamp, WantWords, read_facts,
    },
    found_def,
};
use crate::{
    Netlist,
    model::{Diag, LocIdx, ROOT, Root},
    paths::{BindScope, Want, walk},
};
use names::Resolver;
use std::{path::Path, sync::Arc};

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
        let Ok(stamp) = Stamp::of(&path).and_then(|s| {
            std::fs::File::open(&path)?;
            Ok(s)
        }) else {
            diags.push(file_missing(file, &path, loc));
            continue;
        };
        let Some(scoped) = sim_dspf_target(net, scope) else {
            diags.push(scope_unknown(scope, file, loc));
            continue;
        };
        let option = SimDspfOption {
            file,
            scope,
            loc,
            rail,
        };
        let mut found = Vec::new();
        match back_annotate(net, &option, scoped, &path, stamp, &mut found) {
            Ok(dspf) => {
                diags.append(&mut found);
                net.dspf.push(Dspf::BackAnnotated(dspf));
            }
            // (the diagnostics of the names come once the file is read)
            Err(e) => diags.push(read_failed(file, &e, loc)),
        }
    }
    diags
}

/// One `.option sim_dspf`: the file and the scope as written, its line,
/// and whether the deck sets `.option sim_dspf_rail=on`.
struct SimDspfOption<'a> {
    file: &'a str,
    scope: Option<&'a str>,
    loc: LocIdx,
    rail: bool,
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
        let index = self.nets.len() as u32;
        for p in &b.inst_pins {
            let (instance, pin) = b.inst_pin(p);
            self.resolver.record(index, &b.name, instance, pin);
        }
        self.nets.push(DspfNet::of(&rb));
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
) -> Result<BackAnnotatedDspf, ReadError> {
    let heads = read_facts(path, WantWords::No)?;
    let chars = heads.facts.chars;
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
    let mut lines = Lines::open(path, LineStart::FILE, Ahead::Thread)?;
    let sink = BackAnnotSink {
        resolver,
        nets: Vec::with_capacity(keys.len()),
    };
    let sink = Scanner::new(&source.facts, sink, BlockLimit::FULL).run(&mut lines)?;
    // the second pass read the blocks that the first named: the keys of
    // the first go with them
    stamp.check(path)?;
    if sink.nets.len() != keys.len() {
        return Err(ReadError::Changed);
    }
    let BackAnnotSink { resolver, mut nets } = sink;
    for (n, k) in nets.iter_mut().zip(keys) {
        n.key = k;
    }
    let fit = resolver.finish();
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
    Ok(BackAnnotatedDspf {
        blocks: DspfBlocks::new(option.file.to_owned(), source, nets),
        scope: option.scope.map(str::to_owned),
        target: scoped.target,
        rail: option.rail,
        fit: FitSummary {
            unmatched: fit.unmatched_blocks(),
            below: fit.below,
            pins: fit.pins,
            hierarchical: fit.hierarchical,
            not_expanded: fit.not_expanded,
        },
    })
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
/// no scope, else an instance path ([`instance_scope`]), else a
/// definition. `None`: it names neither.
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
    if let Some(found) = instance_scope(net, s) {
        return Some(found);
    }
    let d = found_def(net, s)?;
    Some(Scoped {
        target: Target::Def(d),
        bind: BindScope::of_definition(net, d),
    })
}

/// The instance that the scope `s` of a `.option sim_dspf` names: its path
/// as written (`/` or `.` between the names), else, for one name, the
/// instance whose name is that name with an `X` in front. HSPICE reads the
/// scope `top` as the instance `xtop` when there is one, also when `top`
/// is a subckt (kit `scripts/hspice_kit/dspf_hier`: `hier_scope_twice`,
/// `hier_scope_x_dropped`).
fn instance_scope(net: &Netlist, s: &str) -> Option<Scoped> {
    let p = s.to_ascii_lowercase().replace('/', ".");
    let with_x = (!p.contains('.')).then(|| format!("x{p}"));
    [Some(p), with_x].into_iter().flatten().find_map(|p| {
        let w = walk(net, &p, Want::Instance).ok()?;
        let end = w.end_instance()?;
        Some(Scoped {
            target: Target::Instance(w.path.clone(), end.def()),
            bind: end.scope.clone(),
        })
    })
}

/// The scopes of a `.option sim_dspf`, and the instance that the `X` lines
/// below them bind in: the instance of an instance path, else an instance
/// of the definition that sees the definitions it is written inside.
struct Scoped {
    target: Target,
    bind: BindScope,
}
