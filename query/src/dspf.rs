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
//! (`gnd`) holds ground.

mod scan;

use crate::{
    DefLookup, Netlist,
    api::{DefParasitics, DspfFile, Level, Parasitics},
    model::{DefId, Diag, ElemKind, LocIdx, ROOT, Root},
    names::FxMap,
    netkey::GROUND_KEY,
    paths::{Want, walk},
    show::plural,
};
use scan::{DspfScan, is_dspf, scan};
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
}

impl Dspf {
    fn new(
        file: String,
        mode: Mode,
        scope: Option<String>,
        target: Target,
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
        }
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
        for (def, nets) in group_blocks(net, s, &defs) {
            net.dspf.push(Dspf::new(
                file.clone(),
                Mode::Included,
                None,
                Target::Def(def),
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
        let Some(target) = sim_dspf_target(net, scope) else {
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
        let mut s = scan(&String::from_utf8_lossy(&bytes), None);
        for n in &mut s.nets {
            n.key = net.syms.get(&n.name).map(|s| net.net_key(s));
        }
        let def = target.def();
        let unmatched = unmatched_nets(net, def, &s.nets);
        diags.extend(unmatched_diag(
            net,
            def,
            file,
            loc,
            &unmatched,
            s.nets.len(),
        ));
        let unmatched = unmatched.len();
        let mut dspf = Dspf::new(
            file.to_owned(),
            Mode::SimDspf,
            scope.map(str::to_owned),
            target,
            s.nets,
        );
        dspf.unmatched = unmatched;
        dspf.rail = rail;
        net.dspf.push(dspf);
    }
    diags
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
fn sim_dspf_target(net: &Netlist, scope: Option<&str>) -> Option<Target> {
    let Some(s) = scope else {
        let root = match net.root {
            Root::Subckt(id) => id,
            _ => ROOT,
        };
        return Some(Target::Instance(String::new(), root));
    };
    if let Some(d) = found_def(net, s) {
        return Some(Target::Def(d));
    }
    let p = s.to_ascii_lowercase().replace('/', ".");
    let w = walk(net, &p, Want::Instance).ok()?;
    Some(Target::Instance(w.path.clone(), w.end_instance()?.def()))
}

/// The names of the blocks `nets` that name no net of `def` (no pin and
/// no port).
fn unmatched_nets<'a>(net: &Netlist, def: DefId, nets: &'a [DspfNet]) -> Vec<&'a str> {
    let d = &net.defs[def.idx()];
    let index = net.net_index(def);
    nets.iter()
        .filter(|n| {
            !n.key.is_some_and(|k| {
                !index.pins_of(net.joined_key(def, k)).is_empty()
                    || d.ports.iter().any(|&p| net.net_key(p) == k)
            })
        })
        .map(|n| n.name.as_str())
        .collect()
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
                }
            })
            .collect()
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
