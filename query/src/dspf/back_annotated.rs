//! A DSPF of `.option sim_dspf` at the load ([`attach_sim_dspf`]): the
//! names of its blocks matched to the nets of the scope (module `names`
//! for the names below the scope, module `terminal` for the pins of its
//! `*|I` records), then its blocks read.

mod names;
mod terminal;

pub(super) use names::{BlocksBelow, EXAMPLES, Misses, NameFit, PinCounts, Reason};

use super::{
    Dspf, Mode, Target,
    diags::{FitPlace, fit_diags, too_large, unmatched_diag},
    format::{
        BLOCK_LIMIT, BlockLimit, Chars, DspfNet, LineStart, Lines, ReadBlock, Scanner, Sink,
        Source, Stamp, read_facts,
    },
    found_def,
};
use crate::{
    Netlist,
    api::Level,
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
    let mut lines = Lines::open(path, LineStart::FILE)?;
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
