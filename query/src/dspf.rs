//! DSPF parasitic files (section "DSPF" of `golden/NOTES.md`).
//!
//! A DSPF is SPICE text with structured `*|` comment lines. It arrives in
//! two ways:
//!
//! 1. Included (golden `dspf_included`): the DSPF is the deck, or a file of
//!    it. The parser reads it as netlist text (HSPICE treats `*|` lines as
//!    comments). A file with a `*|DSPF` line in its first 50 lines is also
//!    scanned here: the R and C lines of a `*|NET` block are parasitics,
//!    not devices ([`attach_included`]), and every node of the block maps
//!    to the logical net of the block.
//! 2. `.option sim_dspf="[scope] file"` (golden `dspf_backannot`): the
//!    pre-layout netlist gives the nets, and only the `*|NET` blocks of the
//!    file are read, to give parasitics to the nets of the scope
//!    ([`attach_sim_dspf`]). The scope is a subckt name (every instance of
//!    it) or an instance name. No scope: the top level.
//!
//! The scanner (module `scan`) reads lines, not statements: a `*|` record or an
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

mod below;
mod fit_diags;
mod lookup;
mod scan;
mod terminal;

pub(crate) use lookup::ScopeLevel;

use crate::{
    DefLookup, Netlist,
    api::{DefParasitics, DspfFile, DspfPins, Level, Parasitics},
    flat::Flattened,
    model::{DefId, Diag, ElemKind, LocIdx, ROOT, Root},
    names::FxMap,
    netkey::GROUND_KEY,
    paths::{BindScope, Want, walk},
    show::plural,
};
use below::{BlocksBelow, Chars, NameFit, PinCounts, resolve_names};
use fit_diags::{FitPlace, fit_diags};
use scan::{BackAnnotScan, DspfScan, is_dspf, scan, scan_back_annotation};
use std::path::Path;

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

/// One `*|NET` block.
#[derive(Debug, Default)]
pub(crate) struct DspfNet {
    /// The net name, as the DSPF writes it.
    pub(crate) name: String,
    /// Its net key (see [`crate::netkey`]), when the deck has the name.
    pub(crate) key: Option<u32>,
    total_cap: Option<f64>,
    r_count: u64,
    /// The sum of the values that were read as numbers; `r_unread` values
    /// were not (a parameter name, a value on a `+` line).
    r_sum: f64,
    r_unread: u64,
    c_count: u64,
    c_sum: f64,
    c_unread: u64,
    pins: u32,
    /// The net keys of its nodes that the deck has, sorted, each once.
    pub(crate) nodes: Vec<u32>,
}

impl DspfNet {
    /// Adds the value of a parasitic of type `letter` (`r` or `c`).
    fn add_value(&mut self, letter: char, value: Option<f64>) {
        let (count, sum, unread) = if letter == 'r' {
            (&mut self.r_count, &mut self.r_sum, &mut self.r_unread)
        } else {
            (&mut self.c_count, &mut self.c_sum, &mut self.c_unread)
        };
        *count += 1;
        match value {
            Some(v) => *sum += v,
            None => *unread += 1,
        }
    }
}

/// One DSPF file, for one definition.
#[derive(Debug)]
pub(crate) struct Dspf {
    pub(crate) file: String,
    mode: Mode,
    /// The scope of `.option sim_dspf`, as written.
    scope: Option<String>,
    target: Target,
    pub(crate) nets: Vec<DspfNet>,
    /// The net key of each block name: its index in `nets`.
    pub(crate) by_name: FxMap<u32, u32>,
    /// [`Mode::Included`]: the net key of each node of a block: its index
    /// in `nets` (the first block that names it).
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
}

impl Dspf {
    fn new(
        file: String,
        mode: Mode,
        scope: Option<String>,
        target: Target,
        chars: Chars,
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
        Dspf {
            file,
            mode,
            scope,
            target,
            nets,
            by_name,
            by_node,
            unmatched: 0,
            rail: false,
            divider: chars.divider,
            below: BlocksBelow::default(),
            pins: PinCounts::default(),
            hierarchical: false,
        }
    }

    /// The parasitics of block `i`.
    fn parasitics(&self, i: u32) -> Parasitics {
        let n = &self.nets[i as usize];
        let mut caveats = Vec::new();
        let unread = n.r_unread + n.c_unread;
        if unread > 0 {
            let count = usize::try_from(unread).unwrap_or(usize::MAX);
            caveats.push(format!(
                "{unread} parasitic value{} of `{}` {} not read as a number (a parameter name, or a value on a `+` line): the sum of {} is not given",
                plural(count, "", "s"),
                n.name,
                plural(count, "was", "were"),
                match (n.r_unread > 0, n.c_unread > 0) {
                    (true, true) => "the resistors and of the capacitors",
                    (true, false) => "the resistors",
                    _ => "the capacitors",
                }
            ));
        }
        if self.mode == Mode::SimDspf && !self.rail {
            caveats.push("the numbers are those of the file: in a DC-only deck HSPICE skips each net as a power rail net, and expands no parasitics, unless `.option sim_dspf_rail=on` is set (golden `dspf_backannot`); other analyses were not probed".to_owned());
        }
        Parasitics {
            file: self.file.clone(),
            total_cap: n.total_cap,
            r_count: n.r_count,
            r_sum: (n.r_unread == 0).then_some(n.r_sum),
            c_count: n.c_count,
            c_sum: (n.c_unread == 0).then_some(n.c_sum),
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
}

/// The definition that `name` names (the rule of `Netlist::find_def`).
fn found_def(net: &Netlist, name: &str) -> Option<DefId> {
    match net.find_def(name) {
        DefLookup::Found(id) => Some(id),
        _ => None,
    }
}

/// Scans the included DSPF files and marks their parasitic R and C. Runs
/// before the hierarchy analysis, so that the device counts leave them out,
/// and before any query, because it adds the block names that the deck
/// does not have to the names.
pub(crate) fn attach_included(net: &mut Netlist) -> Vec<Diag> {
    let mut diags = Vec::new();
    let mut scans = scan_included(net);
    if scans.iter().all(Option::is_none) {
        return diags;
    }
    let block_defs = mark_parasitics(net, &mut scans);
    for (f, (s, defs)) in scans.into_iter().zip(block_defs).enumerate() {
        let Some(s) = s else {
            continue;
        };
        diags.extend(stray_diag(f, &s));
        let file = net.files[f].path.clone();
        let chars = Chars {
            divider: s.divider,
            delimiter: s.delimiter,
        };
        for (def, nets) in group_blocks(net, s, &defs) {
            if net.flattened(def).is_none() {
                net.flattened
                    .push(Flattened::new(def, file.clone(), chars.divider));
            }
            net.dspf.push(Dspf::new(
                file.clone(),
                Mode::Included,
                None,
                Target::Def(def),
                chars,
                nets,
            ));
        }
    }
    diags
}

/// The scan of each file of the deck that is a DSPF (a whole file, not a
/// `.lib` section), by file.
fn scan_included(net: &Netlist) -> Vec<Option<DspfScan>> {
    let key_of = |name: &str| net.syms.get(name).map(|s| net.net_key(s));
    net.files
        .iter()
        .map(|f| (f.section.is_none() && is_dspf(&f.text)).then(|| scan(&f.text, Some(&key_of))))
        .collect()
}

/// Marks the elements of the deck on the parasitic lines of `scans`, and
/// adds their nodes that are nodes of the block, as the parser read them,
/// to the nodes of the block. Returns the definition of each block (the
/// one that holds its first parasitic), by file.
fn mark_parasitics(net: &mut Netlist, scans: &mut [Option<DspfScan>]) -> Vec<Vec<Option<DefId>>> {
    let mut block_def: Vec<Vec<Option<DefId>>> = scans
        .iter()
        .map(|s| {
            s.as_ref()
                .map_or_else(Vec::new, |s| vec![None; s.nets.len()])
        })
        .collect();
    let mut marked: Vec<(u32, u32)> = Vec::new();
    for (di, d) in net.defs.iter().enumerate() {
        for (ei, e) in d.elements.iter().enumerate() {
            if e.alter.is_some() || !matches!(e.kind, ElemKind::Resistor | ElemKind::Capacitor) {
                continue;
            }
            let f = e.loc.file as usize;
            let Some(Some(s)) = scans.get_mut(f) else {
                continue;
            };
            let Ok(j) = s.lines.binary_search_by_key(&e.loc.line, |x| x.line) else {
                continue;
            };
            marked.push((di as u32, ei as u32));
            let line = s.lines[j];
            let b = line.block as usize;
            block_def[f][b].get_or_insert(DefId(di as u32));
            s.nets[b].nodes.extend(
                d.element_pins(e)
                    .iter()
                    .enumerate()
                    .filter(|&(k, _)| line.pin.holds(k))
                    .map(|(_, &p)| net.net_key(p)),
            );
        }
    }
    for (di, ei) in marked {
        net.defs[di as usize].elements[ei as usize].parasitic = true;
    }
    block_def
}

/// The warning of the R and C lines in the blocks of file `f` that are not
/// parasitics.
fn stray_diag(f: usize, s: &DspfScan) -> Option<Diag> {
    let line = s.stray_line?;
    let n = s.stray;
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

/// The blocks of the included DSPF `s` by definition (`defs`: the
/// definition of each block), in the order of their first block, each with
/// its net key and its nodes. A block with no parasitic goes to the
/// `.SUBCKT` of the file, else to the top level.
fn group_blocks(
    net: &mut Netlist,
    s: DspfScan,
    defs: &[Option<DefId>],
) -> Vec<(DefId, Vec<DspfNet>)> {
    let fallback = s
        .subckt
        .as_deref()
        .and_then(|n| found_def(net, n))
        .unwrap_or(ROOT);
    let mut groups: Vec<(DefId, Vec<DspfNet>)> = Vec::new();
    for (b, mut n) in s.nets.into_iter().enumerate() {
        // an internal net is often named only on its `*|NET` line
        let sym = net.syms.intern(&n.name);
        let k = net.net_key(sym);
        n.key = Some(k);
        n.nodes.push(k);
        // ground maps to a block named for it only
        n.nodes.retain(|&x| x != GROUND_KEY || k == GROUND_KEY);
        n.nodes.sort_unstable();
        n.nodes.dedup();
        let def = defs[b].unwrap_or(fallback);
        match groups.iter_mut().find(|g| g.0 == def) {
            Some(g) => g.1.push(n),
            None => groups.push((def, vec![n])),
        }
    }
    groups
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
        let Ok(bytes) = std::fs::read(&path) else {
            diags.push(Diag {
                level: Level::Warning,
                code: "dspf_file_missing",
                message: format!(
                    "`.option sim_dspf` names `{file}`, which cannot be read (looked for `{}`): its parasitics are not given",
                    path.display()
                ),
                loc: Some(loc),
            });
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
        let text = String::from_utf8_lossy(&bytes);
        let mut dspf = back_annotate(net, &option, scoped, &text, &mut diags);
        dspf.rail = rail;
        net.dspf.push(dspf);
    }
    diags
}

/// One `.option sim_dspf`: the file and the scope as written, and its line.
struct SimDspfOption<'a> {
    file: &'a str,
    scope: Option<&'a str>,
    loc: LocIdx,
}

/// The back-annotated file `text` of `option`, whose scope is `scoped`:
/// scans it, matches each `*|NET` name to a net of the scope (as written,
/// else as a path below the scope) and each `*|I` record to a pin, and
/// adds the diagnostics of the names that do not fit to `diags`.
fn back_annotate(
    net: &Netlist,
    option: &SimDspfOption<'_>,
    scoped: Scoped,
    text: &str,
    diags: &mut Vec<Diag>,
) -> Dspf {
    let BackAnnotScan { mut scan, pins } = scan_back_annotation(text);
    for n in &mut scan.nets {
        n.key = net.syms.get(&n.name).map(|s| net.net_key(s));
    }
    let chars = Chars {
        divider: scan.divider,
        delimiter: scan.delimiter,
    };
    let def = scoped.target.def();
    let fit: NameFit = resolve_names(net, scoped.bind, chars, &scan.nets, &pins);
    let unmatched: Vec<&str> = fit.unmatched.iter().map(String::as_str).collect();
    diags.extend(unmatched_diag(
        net,
        def,
        option.file,
        option.loc,
        &unmatched,
        scan.nets.len(),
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
    let mut dspf = Dspf::new(
        option.file.to_owned(),
        Mode::SimDspf,
        option.scope.map(str::to_owned),
        scoped.target,
        chars,
        scan.nets,
    );
    dspf.unmatched = fit.unmatched_blocks();
    dspf.pins = fit.pins;
    dspf.hierarchical = fit.hierarchical;
    dspf.below = fit.below;
    dspf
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
                    resistors: d.nets.iter().map(|n| n.r_count).sum(),
                    capacitors: d.nets.iter().map(|n| n.c_count).sum(),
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
        Some(DefParasitics {
            nets: d.nets.len(),
            resistors: d.nets.iter().map(|n| n.r_count).sum(),
            capacitors: d.nets.iter().map(|n| n.c_count).sum(),
        })
    }
}
