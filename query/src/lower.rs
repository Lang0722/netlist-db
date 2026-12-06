//! Lowering: from the parser's builders (which keep file positions) to the
//! owned model.
//!
//! The walk follows the segments of each file in document order, and an
//! `.include`/`.lib` segment into the builders of the included file, so the
//! statements of a file included inside a `.subckt` belong to that
//! definition (golden `include_in_subckt`). Each statement is visited once
//! per place it appears, so the work is linear in the size of the input.
//! A file included twice is read twice, as HSPICE reads it (golden
//! `inc_twice`); its diagnostics are reported on the first read only.
//!
//! The statements of a file are lowered in line order (element lines,
//! `.subckt` bodies and the rest interleaved), so the diagnostics of a file
//! are in line order, and each name keeps the spelling of its first
//! appearance in the deck.
//!
//! `X` lines are not bound to definitions here: HSPICE binds them along
//! the instance path (golden `nested_def_dynamic`), so the binding is a
//! query-time job. Only the callee name is kept.

use crate::{
    DefLookup, LoadOptions, Netlist,
    api::{Level, LoadError},
    intern::{Interner, Sym},
    model::{
        Def, DefId, Diag, LineMap, LocIdx, ParamDef, ROOT, Range32, Root, SkippedLine, TextRef,
    },
    text::{LineMemo, num_token, shorten, value_start},
};
use netlist_db::{
    Parsed, Pos, Span,
    ast::{KeyValueBuilder, ValueBuilder},
    instance::{BJT_POSITIONAL, DIODE_POSITIONAL, MOS_POSITIONAL, RCL_POSITIONAL},
    parse_tree::{ASTBuilder, CondLine, LocalAST, Segment, SubcktBuilder},
    parser::MAX_NESTING,
};
use std::collections::{HashMap, HashSet, hash_map::Entry};

mod connect;
mod diagnose;
mod elements;
mod include;
mod merge;
mod parse;
mod prepass;
mod statements;
mod sweeps;

pub(crate) use parse::run_parser;

use include::{IncludeWalk, loc_str};
use merge::{Kind, LineMerge, LineNote, Note, notes};
use prepass::MosPrepass;
use statements::{AnalysisCounts, BinOptionReader, FirstCard, MODEL_TYPES};
use sweeps::Sweeps;

/// The names that lowering adds itself, not from the deck: the value of
/// R/C/L (`r`, `c`, `l`), the parts of a V/I source, `temp`, the names of
/// positional numbers and the model types. The first spelling of one of
/// them in the deck is the spelling that answers show (see
/// [`Interner::with_builtins`]).
fn builtin_names() -> impl Iterator<Item = &'static str> {
    ["r", "c", "l", "dc", "ac", "acphase", "temp"]
        .into_iter()
        .chain(RCL_POSITIONAL)
        .chain(MOS_POSITIONAL)
        .chain(DIODE_POSITIONAL)
        .chain(BJT_POSITIONAL)
        .chain(MODEL_TYPES)
}

/// The model that [`lower`] builds, and the facts of the load that the
/// hierarchy analysis reads.
pub(crate) struct Lowered {
    /// The model, without its files and the results of the later steps of
    /// the load (see [`crate::load`]).
    pub(crate) net: Netlist,
    /// The number of `.prot` regions (diagnostic `protected_region`).
    pub(crate) protected_regions: usize,
    /// By `ParsedId`: the definitions that the top-level statements of the
    /// file were lowered into (one for each read of it).
    pub(crate) file_defs: Vec<Vec<DefId>>,
}

/// Lowers the parser's output `parsed` (with the file texts `texts` and
/// paths `paths`, by `ParsedId`) for the deck of `opts`. `maps` has the
/// line map of each text that left lines out: the lines of the model, and
/// of its messages, are those of the files ([`FileAt`]). Fails only for a
/// bad `opts.top`.
pub(crate) fn lower(
    parsed: &Parsed,
    texts: &[String],
    paths: &[String],
    maps: &[Option<LineMap>],
    opts: &LoadOptions,
) -> Result<Lowered, LoadError> {
    let mut lower = Lower::new(parsed, texts, paths, maps);
    lower.run(opts)?;
    Ok(lower.finish())
}

/// The state of one lowering.
struct Lower<'p> {
    parsed: &'p Parsed,
    /// The file texts, by `ParsedId`.
    texts: &'p [String],
    /// The file paths, by `ParsedId`.
    paths: &'p [String],
    /// The line maps of the texts that left lines out, by `ParsedId`.
    maps: &'p [Option<LineMap>],
    /// By `ParsedId`: see [`Lowered::file_defs`].
    file_defs: Vec<Vec<DefId>>,
    net: Netlist,
    includes: IncludeWalk,
    /// The first `.model` card of each name in each scope.
    model_first: HashMap<(DefId, Sym), FirstCard>,
    /// The names in `net.globals`, to keep each one once.
    global_seen: HashSet<Sym>,
    /// The line of the last parser error reported.
    error_line: LineMemo,
    mos: MosPrepass,
    bins: BinOptionReader,
    warned: WarnedFiles<'p>,
    /// The `.alter` block of the statements being lowered.
    alter: Option<u32>,
    /// The `.alter` lines reported as inside a `.subckt`.
    alter_errors: Vec<LocIdx>,
    /// The `.if` blocks open in the level being lowered (its `.subckt`
    /// bodies have their own count).
    open_ifs: u32,
    /// The branches of the `.if` blocks open in the level being lowered
    /// (see `IfChain`).
    ifs: connect::IfChain,
    analysis: AnalysisCounts,
    sweeps: Sweeps,
    protected_regions: usize,
}

/// The files with a warning that is given once for each file, also when
/// the file is read for two `.lib` sections.
#[derive(Default)]
struct WarnedFiles<'p> {
    /// The files with a `non_utf8` warning.
    non_utf8: HashSet<&'p str>,
    /// The files with a `lone_cr` warning.
    lone_cr: HashSet<&'p str>,
}

/// A file of the parse, to make the places of its lines: its index, and
/// the line map of its text when the text left lines out (an included
/// DSPF, see [`LineMap`]). Every `LocIdx` that the lowering makes is made
/// here ([`FileAt::loc`]), so a place names the line of the file, and a
/// file whose text left no lines out costs one branch.
#[derive(Clone, Copy)]
pub(super) struct FileAt<'p> {
    pub(super) file: u32,
    map: Option<&'p LineMap>,
}

impl FileAt<'_> {
    /// The line of the file of line `text_line` of the text (0, no line,
    /// stays 0).
    pub(super) fn line(self, text_line: u32) -> u32 {
        self.map.map_or(text_line, |m| m.file_line(text_line))
    }

    /// The place of line `text_line` of the text.
    pub(super) fn loc(self, text_line: u32) -> LocIdx {
        LocIdx {
            file: self.file,
            line: self.line(text_line),
        }
    }
}

impl<'p> Lower<'p> {
    /// File `pid` of the parse, to make places in it.
    pub(super) fn at(&self, pid: usize) -> FileAt<'p> {
        FileAt {
            file: pid as u32,
            map: self.maps.get(pid).and_then(Option::as_ref),
        }
    }

    fn new(
        parsed: &'p Parsed,
        texts: &'p [String],
        paths: &'p [String],
        maps: &'p [Option<LineMap>],
    ) -> Self {
        let mos = MosPrepass::read(parsed, texts);
        let total_len: usize = texts.iter().map(String::len).sum();
        let mut net = Netlist::empty(Interner::with_builtins(builtin_names()));
        // An estimate of one new name for each 48 bytes of text. It only sizes
        // the name table at the start: a low estimate costs a regrowth, and a
        // high one costs unused memory.
        net.syms.reserve(total_len / 48);
        Lower {
            parsed,
            texts,
            paths,
            maps,
            file_defs: vec![Vec::new(); texts.len()],
            net,
            includes: IncludeWalk::new(parsed.inner.len(), total_len),
            model_first: HashMap::new(),
            global_seen: HashSet::new(),
            error_line: LineMemo::default(),
            mos,
            bins: BinOptionReader::default(),
            warned: WarnedFiles::default(),
            alter: None,
            alter_errors: Vec::new(),
            open_ifs: 0,
            ifs: connect::IfChain::default(),
            analysis: AnalysisCounts::default(),
            sweeps: Sweeps::default(),
            protected_regions: 0,
        }
    }

    fn run(&mut self, opts: &LoadOptions) -> Result<(), LoadError> {
        let top = self.parsed.top_ids[0].0;
        self.start_root(top);
        self.read_top_file(top);
        self.report_after_end(top);
        std::mem::take(&mut self.analysis).write_into(&mut self.net.diags);
        self.net.swept = std::mem::take(&mut self.sweeps).into_swept();
        self.report_unused_overrides(opts);
        self.net.root = self.choose_root(opts)?;
        Ok(())
    }

    /// The model, once the walk is done.
    fn finish(self) -> Lowered {
        let mut net = self.net;
        net.bin_opts = self.bins.options();
        net.skipped.sort();
        net.skipped.dedup();
        Lowered {
            net,
            protected_regions: self.protected_regions,
            file_defs: self.file_defs,
        }
    }

    /// Adds the root (the top level of the top file `top`), and the note of
    /// the title line when the parser read line 1 as a statement.
    fn start_root(&mut self, top: usize) {
        let name = self.net.syms.intern("");
        let loc = self.at(top).loc(1);
        self.net.defs.push(Def::new(name, None, loc, None));
        self.includes.add_def();
        if let Some(title) = &self.parsed.inner[top].1.title {
            let text = &self.texts[top];
            let line = &text[title.line.start..title.line.end()];
            let message = format!("{}. Line: `{}`", title.message, shorten(line.trim()));
            self.diag(Level::Info, "title_line", message, Some(loc));
        }
    }

    /// Lowers the top file `top` into the root.
    fn read_top_file(&mut self, top: usize) {
        let parsed = self.parsed;
        let top_ast = &parsed.inner[top].1;
        self.includes.enter_top(top);
        self.file_defs[top].push(ROOT);
        self.non_utf8(top_ast, top);
        self.walk(top_ast, top, ROOT, 0, true);
        self.includes.leave_top();
        self.net.defs[ROOT.idx()].shrink();
    }

    /// Notes the lines after the `.end` line of the top file `top`, which
    /// are not read.
    fn report_after_end(&mut self, top: usize) {
        let Some(end) = self.parsed.inner[top].1.after_end else {
            return;
        };
        if end.lines == 0 {
            return;
        }
        let (lines, were, they) = if end.lines == 1 {
            ("line", "was", "it does")
        } else {
            ("lines", "were", "they do")
        };
        let message = format!(
            "{} {lines} after `.end` {were} not read: {they} not join this deck, as in HSPICE. A second deck after `.end` (HSPICE runs it as a second job) is not loaded",
            end.lines
        );
        let loc = self.at(top).loc(end.line);
        self.diag(Level::Info, "after_end", message, Some(loc));
    }

    /// Warns about each `.lib` override of `opts` that matched no `.lib`
    /// call.
    fn report_unused_overrides(&mut self, opts: &LoadOptions) {
        let matched = &self.parsed.lib_override_matched;
        for (o, matched) in opts.lib_override.iter().zip(matched) {
            if !matched {
                let message = format!(
                    "the override of section `{}` of \"{}\" (to `{}`) matched no `.lib` call: it changed nothing",
                    o.from,
                    o.file.display(),
                    o.to
                );
                self.diag(Level::Warning, "lib_override_unused", message, None);
            }
        }
    }

    /// The root of the instance paths: `opts.top`, else the top level when
    /// it has first-run element lines.
    fn choose_root(&self, opts: &LoadOptions) -> Result<Root, LoadError> {
        Ok(match &opts.top {
            Some(name) => Root::Subckt(find_top(&self.net, name)?),
            None if self.net.defs[ROOT.idx()]
                .elements
                .iter()
                .any(|e| e.alter.is_none()) =>
            {
                Root::TopLevel
            }
            None => Root::None,
        })
    }

    fn diag(&mut self, level: Level, code: &'static str, message: String, loc: Option<LocIdx>) {
        self.net.diags.push(Diag {
            level,
            code,
            message,
            loc,
        });
    }

    /// `path:line` of `loc`.
    fn loc_str(&self, loc: LocIdx) -> String {
        loc_str(self.paths, loc)
    }

    /// Lowers the segments of `ast` (a file, or a `.subckt` body) of file
    /// `pid` into `def`. `depth` is the number of `.subckt` bodies around
    /// it; `report` is false on a later visit of the file.
    fn walk(&mut self, ast: &'p ASTBuilder, pid: usize, def: DefId, depth: usize, report: bool) {
        for seg in &ast.segments {
            match seg {
                Segment::Local(local) => self.local(local, pid, def, depth, report),
                Segment::Include { res, pos } => self.include(res, *pos, pid, def, depth, report),
                // reached through an `.include` in a `.subckt` body (the
                // parser rejects `.alter` in the body itself)
                Segment::Alter { pos, .. } if def != ROOT => self.alter_in_subckt(*pos, pid, def),
                Segment::Alter { pos, .. } => self.alter_block(*pos, pid),
                Segment::Cond { line, pos } => self.cond_line(line, *pos, pid, def, report),
            }
        }
    }

    /// Starts the `.alter` block at `pos` of file `pid`: the statements
    /// after it belong to it.
    fn alter_block(&mut self, pos: Option<Pos>, pid: usize) {
        let n = self.net.alters.len() as u32 + 1;
        let loc = self.at(pid).loc(pos.map_or(0, |p| p.line_num));
        self.net.alters.push(loc);
        self.alter = Some(n);
        let message = format!(
            ".alter #{n}: answers describe the first run only; the statements of this block (up to the next `.alter`) are not applied"
        );
        self.diag(Level::Info, "alter_block", message, Some(loc));
    }

    /// The query layer does not evaluate `.if` blocks: it reads all branches.
    /// One note for each block says so. It also marks `def` as holding an
    /// `.if` block (`Def::has_if`), and counts the open blocks of the level
    /// (`Lower::open_ifs`).
    fn cond_line(
        &mut self,
        line: &CondLine,
        pos: Option<Pos>,
        pid: usize,
        def: DefId,
        report: bool,
    ) {
        match line {
            CondLine::If(_) => self.open_ifs += 1,
            CondLine::EndIf => self.open_ifs = self.open_ifs.saturating_sub(1),
            CondLine::ElseIf(_) | CondLine::Else => {}
        }
        let text = |span: &netlist_db::Span| -> Box<str> {
            self.texts[pid][span.start..span.end()].into()
        };
        match line {
            CondLine::If(span) => self.ifs.open(text(span)),
            CondLine::ElseIf(span) => self.ifs.next(Some(text(span))),
            CondLine::Else => self.ifs.next(None),
            CondLine::EndIf => self.ifs.close(),
        }
        if !matches!(line, CondLine::If(_)) {
            return;
        }
        self.net.defs[def.idx()].has_if = true;
        if report {
            let loc = self.at(pid).loc(pos.map_or(0, |p| p.line_num));
            let message =
                ".if block: the query layer does not evaluate conditions, so its answers \
                           hold the statements of all branches"
                    .to_owned();
            self.diag(Level::Warning, "if_block", message, Some(loc));
        }
    }

    /// Warns, at its first bad line, that file `pid` (with the AST `ast`)
    /// has bytes that are not UTF-8. One warning for each file: a file
    /// read for two `.lib` sections gives one, for the first section with
    /// such bytes.
    fn non_utf8(&mut self, ast: &ASTBuilder, pid: usize) {
        let paths = self.paths;
        if let Some(line) = ast.non_utf8
            && self.warned.non_utf8.insert(&paths[pid])
        {
            let message = format!(
                "\"{}\" has bytes that are not UTF-8 (the first that was read is on this line): each one was read as a private character, one for each byte value, and the statements were kept",
                paths[pid]
            );
            let loc = self.at(pid).loc(line);
            self.diag(Level::Warning, "non_utf8", message, Some(loc));
        }
    }

    /// Reports an `.alter` line of file `pid` that an `.include` brings into
    /// the body of `def`, once per line. The line is ignored: the
    /// statements after it stay in the run they are in.
    fn alter_in_subckt(&mut self, pos: Option<Pos>, pid: usize, def: DefId) {
        let loc = self.at(pid).loc(pos.map_or(0, |p| p.line_num));
        if self.alter_errors.contains(&loc) {
            return;
        }
        self.alter_errors.push(loc);
        let message = format!(
            "`.alter` inside the body of subckt `{}` (through an `.include`): `.alter` belongs at the top level of the deck. The `.alter` line was ignored, so the statements after it stay in the first run",
            self.net.def_display(def)
        );
        self.diag(Level::Error, "alter_in_subckt", message, Some(loc));
    }

    /// Lowers one `LocalAST` in line order: its statements, its `.subckt`
    /// definitions (with their bodies), its errors and its protected
    /// regions. So the diagnostics of a file are in line order, and a name
    /// gets the spelling of its first appearance.
    fn local(&mut self, local: &'p LocalAST, pid: usize, def: DefId, depth: usize, report: bool) {
        if self.alter.is_none() {
            self.data_blocks(local, pid);
            self.skipped_elements(local, pid, def);
        }
        let notes = if report { notes(local) } else { Vec::new() };
        for (kind, i) in LineMerge::new(local, &notes) {
            match kind {
                Kind::Note => self.note(&notes[i], pid),
                Kind::Subckt => self.subckt(&local.subckt[i], pid, def, depth, report),
                Kind::Element => self.element(&local.instance[i], pid, def, report),
                Kind::Model => self.model(&local.model[i], pid, def),
                Kind::Param => self.param(&local.param[i], pid, def, report),
                Kind::Func => self.func(&local.param_func[i], pid, def, report),
                Kind::Global => self.global(&local.global[i], pid),
                Kind::Connect => self.connect(&local.connect[i], pid, def, report),
                Kind::Option => {
                    let (key, value) = &local.option[i];
                    self.option(key, value.as_ref(), pid, def == ROOT, report);
                }
                Kind::Command => self.command(&local.unknown[i], pid, report),
            }
        }
    }

    /// Keeps the element lines of `local` (file `pid`, in `def`) that an
    /// error skipped (a line that starts with a letter): their pins are
    /// unknown.
    fn skipped_elements(&mut self, local: &LocalAST, pid: usize, def: DefId) {
        let text: &str = &self.texts[pid];
        let mut lines = LineMemo::default();
        for e in &local.errors {
            let Some(p) = e.pos else { continue };
            let line = lines.line_at(pid, text, p.start);
            if line.starts_with(|c: char| c.is_ascii_alphabetic())
                && let Some(name) = line.split_whitespace().next()
            {
                self.net.skipped.push(SkippedLine {
                    def,
                    name: name.to_ascii_lowercase(),
                });
            }
        }
    }

    /// Reports the note `n` of file `pid`.
    fn note(&mut self, n: &LineNote<'_>, pid: usize) {
        let loc = self.at(pid).loc(n.line);
        match n.note {
            Note::Error(e) => self.parse_error(e, pid),
            Note::EndInInclude => {
                // golden `end_in_include`: HSPICE warns `'.end' can not
                // exist in include/lib files, ignored`
                let message = format!(
                    "`.end` in \"{}\", which is an included file (or a `.lib` section): HSPICE ignores it, with a warning, and reads the lines after it. So does the loader",
                    self.paths[pid]
                );
                self.diag(Level::Warning, "end_in_include", message, Some(loc));
            }
            Note::Protected(a, b) => {
                let message = format!(
                    "lines {a}-{b} of {}: protected (`.prot`), not parsed; definitions, elements and counts inside are missing",
                    self.paths[pid]
                );
                self.net.protected = true;
                self.protected_regions += 1;
                self.diag(Level::Warning, "protected_region", message, Some(loc));
            }
        }
    }

    /// Lowers the `.param` statement `kv` of file `pid` into `def`.
    fn param(&mut self, kv: &KeyValueBuilder, pid: usize, def: DefId, report: bool) {
        let text: &'p str = &self.texts[pid];
        let at = self.at(pid);
        let p = kv_param(&mut self.net.syms, text, at, kv, self.alter);
        if report && let Some(t) = p.text {
            self.quote_check(t, p.loc);
        }
        self.net.defs[def.idx()].params.push(p);
    }

    /// Keeps the first-run `.global` node `g` of file `pid`.
    fn global(&mut self, g: &Span, pid: usize) {
        if self.alter.is_some() {
            return;
        }
        let sym = self.net.syms.intern(&self.texts[pid][g.start..g.end()]);
        if self.global_seen.insert(sym) {
            self.net.globals.push(sym);
        }
    }

    /// Adds the definition `s` (in file `pid`) inside `parent`, and lowers
    /// its body.
    fn subckt(
        &mut self,
        s: &'p SubcktBuilder,
        pid: usize,
        parent: DefId,
        depth: usize,
        report: bool,
    ) {
        let texts = self.texts;
        let text: &'p str = &texts[pid];
        let name_str = &text[s.name.start..s.name.end()];
        let loc = self.at(pid).loc(s.name.line_num.get());
        if depth >= MAX_NESTING {
            // only an include chain gets here: the parser limits each file
            if report {
                let message = format!(
                    "`{name_str}` is nested deeper than {MAX_NESTING} definitions (through `.include` lines): its definition is skipped"
                );
                self.diag(Level::Error, "nesting_too_deep", message, Some(loc));
            }
            return;
        }
        let name = self.net.syms.intern(name_str);
        let id = DefId(u32::try_from(self.net.defs.len()).expect("fewer than 2^32 definitions"));
        let mut d = Def::new(name, (parent != ROOT).then_some(parent), loc, self.alter);
        d.text = tref(pid as u32, s.text.start, s.text.end());
        d.text_line = self.at(pid).line(s.text.line_num.get());
        d.ports = s
            .ports
            .iter()
            .map(|p| self.net.syms.intern(&text[p.start..p.end()]))
            .collect();
        let at = self.at(pid);
        d.defaults = s
            .params
            .iter()
            .map(|kv| kv_param(&mut self.net.syms, text, at, kv, self.alter))
            .collect();
        if report {
            for p in &d.defaults {
                if let Some(t) = p.text {
                    self.quote_check(t, p.loc);
                }
            }
        }
        self.net.defs.push(d);
        self.includes.add_def();
        self.net.defs[parent.idx()].nested.push(id);
        // a definition in an `.alter` block is not a first-run definition
        if self.alter.is_none() {
            match self.net.def_index.entry((parent, name)) {
                Entry::Vacant(v) => {
                    v.insert(id);
                }
                Entry::Occupied(o) => {
                    let first = *o.get();
                    self.duplicate(id, first, parent);
                }
            }
        }
        // the `.if` blocks of the parent are not open in the body
        let parent_ifs = std::mem::take(&mut self.open_ifs);
        let parent_chain = std::mem::take(&mut self.ifs);
        self.walk(&s.ast, pid, id, depth + 1, report);
        self.open_ifs = parent_ifs;
        self.ifs = parent_chain;
        self.net.defs[id.idx()].shrink();
    }

    /// Records that `dup` has the name of `first`, in the same scope.
    /// HSPICE rejects the deck at the top level (golden `dup_subckt`) and
    /// inside a definition (`hier_dup_nested`). The message names the two
    /// include lines when one definition is read twice (golden
    /// `inc_twice`, `lib_twice`).
    fn duplicate(&mut self, dup: DefId, first: DefId, parent: DefId) {
        let loc = self.net.defs[dup.idx()].loc;
        self.net.defs[dup.idx()].dup_of = Some(first);
        let f = &mut self.net.defs[first.idx()];
        f.has_dup = true;
        f.first_dup.get_or_insert(loc);
        let first_loc = f.loc;
        let what = self
            .includes
            .read_twice(
                self.paths,
                first_loc,
                loc,
                self.includes.def_site(first),
                self.includes.def_site(dup),
            )
            .unwrap_or_else(|| format!("the first is at {}", self.loc_str(first_loc)));
        let shown = self.net.def_display(dup);
        let message = if parent == ROOT {
            format!(
                "duplicated subckt definition `{shown}` ({what}): HSPICE rejects this deck (golden `dup_subckt`). Queries use the first definition"
            )
        } else {
            format!(
                "duplicated subckt definition `{shown}` ({what}): HSPICE rejects this deck, also for two definitions with one name inside `{}` (golden `hier_dup_nested`). Queries use the first definition",
                self.net.def_display(parent)
            )
        };
        self.diag(Level::Error, "duplicate_subckt", message, Some(loc));
    }
}

/// The definition `LoadOptions::top` names (see [`Netlist::find_def`]).
fn find_top(net: &Netlist, name: &str) -> Result<DefId, LoadError> {
    match net.find_def(name) {
        DefLookup::Found(id) => Ok(id),
        DefLookup::NotFound => Err(LoadError::NoTopLevel(format!(
            "no subckt named `{name}` (from `top`)"
        ))),
        DefLookup::Ambiguous(names) => Err(LoadError::NoTopLevel(format!(
            "`{name}` names {} nested definitions ({}): pass the qualified name",
            names.len(),
            names.join(", ")
        ))),
    }
}

/// The `name=value` parameter `kv` of file `text`.
fn kv_param(
    syms: &mut Interner,
    text: &str,
    at: FileAt<'_>,
    kv: &KeyValueBuilder,
    alter: Option<u32>,
) -> ParamDef {
    let name = syms.intern(&text[kv.k.start..kv.k.end()]);
    let from = value_start(text, kv.k.end());
    value_param(name, &kv.v, text, at, kv.k.line_num.get(), from, alter)
}

/// The value of the text `s` of a parameter when all of it is one number
/// (with a scale factor or letters after it, which HSPICE ignores:
/// `1f`, `10pF`), as the queries read the value of a parameter: `2*k` is
/// no number. The DSPF reader sums the R and C values so too.
pub(crate) fn whole_number(s: &str) -> Option<f64> {
    netlist_expr::scan_number(s)
        .filter(|&(_, n)| n == s.len())
        .map(|(x, _)| x)
}

/// The parameter `name` with the value `v`. For a number, its text is
/// looked for at byte `from` (after spaces), and kept only when it reads
/// as the same number.
fn value_param(
    name: Sym,
    v: &ValueBuilder,
    text: &str,
    at: FileAt<'_>,
    line: u32,
    from: Option<usize>,
    alter: Option<u32>,
) -> ParamDef {
    match *v {
        ValueBuilder::Expr(sp) => {
            let num = whole_number(&text[sp.start..sp.end()]);
            ParamDef {
                name,
                text: Some(tref(at.file, sp.start, sp.end())),
                num,
                loc: at.loc(sp.line_num.get()),
                alter,
            }
        }
        ValueBuilder::Num(x) => {
            let found = from.and_then(|from| num_token(text, from, x));
            ParamDef {
                name,
                text: found.map(|(s, e)| tref(at.file, s, e)),
                num: Some(x),
                loc: at.loc(line),
                alter,
            }
        }
    }
}

#[inline]
fn tref(file: u32, start: usize, end: usize) -> TextRef {
    // `load` checked that every file is shorter than 4 GiB
    TextRef {
        file,
        start: start as u32,
        end: end as u32,
    }
}

#[inline]
fn range32(start: usize, end: usize) -> Range32 {
    let to32 =
        |n: usize| u32::try_from(n).expect("fewer than 2^32 pins or parameters in a definition");
    Range32 {
        start: to32(start),
        end: to32(end),
    }
}

#[cfg(test)]
mod tests;
