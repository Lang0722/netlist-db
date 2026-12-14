//! The names of a deck: what each level defines (subckts, models,
//! parameters, functions, ports), and the places that name a definition
//! (the subckt of an `X` line, its pins, the model of a device).
//!
//! The levels follow the text: a `.subckt` body is a level inside the
//! level that holds it, and an included file is read into the level of its
//! include line. A name is looked for in its level, then in the levels
//! around it. This is where a reader finds a definition; which definition
//! HSPICE uses for an instance (`.option parhier`, the values passed on
//! `X` lines) is a question for `netlist-query`.
use crate::deck::DeckFile;
use netlist_db::{
    Parsed, Span,
    ast::{KeyValueBuilder, ModelBuilder, ValueBuilder},
    instance::{InstanceBuilder, InstanceCtxBuilder, SourceBuilder},
    parse_tree::{ASTBuilder, LocalAST, Segment, SubcktBuilder},
};
use std::collections::{HashMap, HashSet};

/// What a definition is
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum DefKind {
    Subckt,
    Model,
    Param,
    Func,
    Port,
}

/// One definition: its name, and for a subckt its body.
#[derive(Debug)]
pub struct Def {
    pub kind: DefKind,
    pub file: usize,
    /// The name, in its file
    pub name: Span,
    /// The level that holds the definition
    pub level: usize,
    /// For a subckt: the level of its body, its ports in order, and its
    /// text from `.subckt` to `.ends`
    pub body: Option<Body>,
}

#[derive(Debug)]
pub struct Body {
    pub level: usize,
    pub ports: Vec<usize>,
    pub text: Span,
}

/// A level: the top level of a file read as a whole, a `.lib` section read
/// for itself, or a `.subckt` body.
#[derive(Debug, Default)]
pub struct Level {
    pub parent: Option<usize>,
    /// The subckt whose body the level is; `None` for the level of a file
    pub owner: Option<usize>,
    /// The definitions of the level by kind and lowercase name, in the
    /// order of the text
    names: HashMap<(DefKind, String), Vec<usize>>,
}

/// What a place names
#[derive(Debug, Clone, Copy)]
pub enum SiteKind {
    /// The subckt name of an `X` line
    Callee,
    /// The node number `at` (from 0) of the `X` line named `element`,
    /// which calls `callee`
    Pin {
        element: Span,
        callee: Span,
        at: u32,
    },
    /// The model name of a device
    Model,
    /// The name of an element (its first word)
    Element,
    /// A node of an element that is not an `X` line
    Node,
    /// The key of a `key=value` of the element `element`; on an `X` line,
    /// `callee` is the subckt that it calls, whose parameter the key names
    Key { element: Span, callee: Option<Span> },
    /// The key of a `key=value` of a `.model` card
    CardKey,
    /// A value that is an expression: its names are parameters and
    /// functions
    Expr,
    /// The value of an R, C or L line, written with no model after it. A
    /// word that is the whole of it is a model when a `.model` card of
    /// that name is visible, else an expression (as netlist-query reads
    /// the line: `query/src/rcl.rs`, golden `res_model`).
    ModelOrValue,
    /// An argument in the header of the `.param` function number `func`
    /// (of [`Index::arguments`]), or the body of that function: a name in
    /// it is an argument, else a parameter or a function
    Function { func: u32 },
}

/// A value that is written as an expression, where the editor can show
/// what it evaluates to
#[derive(Debug, Clone, Copy)]
pub struct ValueSite {
    /// The byte after the value (after its closing quote)
    pub end: usize,
    pub owner: ValueOwner,
}

/// Whose value a [`ValueSite`] is
#[derive(Debug, Clone, Copy)]
pub enum ValueOwner {
    /// The `.param` named `name`
    Param { name: Span },
    /// The parameter `key` of the element named `element`
    Element { element: Span, key: ValueKey },
}

/// Which parameter of an element a value is
#[derive(Debug, Clone, Copy)]
pub enum ValueKey {
    /// The value of an R, C or L line, which the answers name `r`, `c`
    /// or `l`
    Main,
    /// A `key=value` of the line
    Named(Span),
}

/// A place of a file that names a definition. (The line of `span`, and
/// of the spans of `kind`, is not kept: it is 1.)
#[derive(Debug, Clone, Copy)]
pub struct Site {
    pub span: Span,
    pub kind: SiteKind,
    /// The level that holds the line
    pub level: usize,
}

/// A [`Site`] as the index keeps it: 20 bytes. A deck has one for nearly
/// every word, so their size is the size of the index (a `Site` is 64
/// bytes: 141 MB for a deck of 9 MB with 2.3 million of them).
#[derive(Debug, Clone, Copy)]
struct Packed {
    start: u32,
    len: u32,
    level: u32,
    /// For a pin and a key: its statement, in `FileIndex::statements`;
    /// for the text of a function: the number of the function
    of: u32,
    /// The kind in the low byte ([`code`]); above it, the number of a pin
    kind_and_pin: u32,
}

/// The spans that the sites of one statement share: the name of the
/// element and the subckt that an `X` line calls (a length of 0: none)
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
struct Statement {
    element: (u32, u32),
    callee: (u32, u32),
}

/// The numbers of the kinds of a [`Packed`]
mod code {
    pub const CALLEE: u32 = 0;
    pub const PIN: u32 = 1;
    pub const MODEL: u32 = 2;
    pub const ELEMENT: u32 = 3;
    pub const NODE: u32 = 4;
    pub const KEY: u32 = 5;
    pub const CARD_KEY: u32 = 6;
    pub const EXPR: u32 = 7;
    pub const FUNCTION: u32 = 8;
    pub const MODEL_OR_VALUE: u32 = 9;
}

/// The most pins of an `X` line that have a site (the number of a pin
/// has 24 bits)
const MAX_PIN: u32 = (1 << 24) - 1;

/// `span` as two numbers of 32 bits; `None` for a span past 4 GiB of its
/// text
fn narrow(span: &Span) -> Option<(u32, u32)> {
    Some((u32::try_from(span.start).ok()?, span.len))
}

fn wide((start, len): (u32, u32)) -> Span {
    let start = start as usize;
    Span::new(start, start + len as usize, 1)
}

/// An include line and the file it reads
#[derive(Debug)]
pub struct IncludeLine {
    /// The line, from 1
    pub line: u32,
    /// The file (or section) read, by `ParsedId`; `None` when it could not
    /// be read
    pub target: Option<usize>,
}

/// The part of a file that is the text of a subckt
#[derive(Debug, Clone, Copy)]
struct Extent {
    start: usize,
    end: usize,
    level: usize,
}

#[derive(Debug, Default)]
struct FileIndex {
    /// The level that the file was read into; `None` for a file that no
    /// level reads
    level: Option<usize>,
    /// Sorted by start
    sites: Vec<Packed>,
    /// What the sites of a statement share
    statements: Vec<Statement>,
    extents: Vec<Extent>,
    includes: Vec<IncludeLine>,
    /// Sorted by end
    values: Vec<ValueSite>,
    /// The number of lines of the file before its text (a `.lib` section)
    base_line: Option<u32>,
    /// The title line of the file: line 1 of a deck, which HSPICE does
    /// not read
    title: Option<Span>,
}

#[derive(Debug, Default)]
pub struct Index {
    pub levels: Vec<Level>,
    pub defs: Vec<Def>,
    /// The names of the `.global` statements of the deck, in lowercase
    globals: HashSet<String>,
    /// The arguments of each `.param` function, in the order of the text
    functions: Vec<Vec<Span>>,
    files: Vec<FileIndex>,
}

impl Index {
    /// Reads the names of `parsed`, whose texts are `files`. Each file is
    /// read once, into the level of its first include line.
    pub fn build(parsed: &Parsed, files: &[DeckFile]) -> Index {
        let mut build = Build {
            parsed,
            files,
            index: Index {
                files: (0..files.len()).map(|_| FileIndex::default()).collect(),
                ..Index::default()
            },
        };
        for top in &parsed.top_ids {
            if build.index.files[top.0].level.is_none() {
                let level = build.new_level(None, None);
                build.file(top.0, level);
            }
        }
        for (file, (_, ast)) in build.index.files.iter_mut().zip(&parsed.inner) {
            file.title = ast.title.as_ref().filter(|t| t.skipped).map(|t| t.line);
        }
        for file in &mut build.index.files {
            file.sites.sort_by_key(|site| site.start);
            file.values.sort_by_key(|value| value.end);
            // (the lists grew by doubling)
            file.sites.shrink_to_fit();
            file.statements.shrink_to_fit();
            file.values.shrink_to_fit();
        }
        build.index
    }

    /// Whether a node named `name` is one net in every cell that has no
    /// port of that name: ground (`0`, `gnd`, `gnd!`, `ground`) and the
    /// names of `.global` (golden `global_net`).
    pub fn is_global(&self, name: &str) -> bool {
        let name = name.to_lowercase();
        matches!(name.as_str(), "0" | "gnd" | "gnd!" | "ground") || self.globals.contains(&name)
    }

    /// The level of the cell that holds level `level`: the body of the
    /// innermost subckt around it, else the level of its file (an
    /// `.alter` block is of the cell around it).
    pub fn cell(&self, level: usize) -> usize {
        let mut at = level;
        while self.levels[at].owner.is_none()
            && let Some(parent) = self.levels[at].parent
        {
            at = parent;
        }
        at
    }

    /// The title line of file `file`, when it has one
    pub fn title(&self, file: usize) -> Option<Span> {
        self.files[file].title
    }

    /// The number of lines of its file before the text of file `file`
    pub fn base_line(&self, file: usize) -> u32 {
        self.files[file].base_line.unwrap_or(0)
    }

    /// The level of byte `offset` of file `file`: the innermost subckt
    /// body that holds it, else the level that the file was read into.
    pub fn level_at(&self, file: usize, offset: usize) -> Option<usize> {
        let f = &self.files[file];
        f.extents
            .iter()
            .filter(|e| (e.start..e.end).contains(&offset))
            .min_by_key(|e| e.end - e.start)
            .map(|e| e.level)
            .or(f.level)
    }

    /// The site that `packed` of file `file` stands for
    fn site(&self, file: usize, packed: &Packed) -> Site {
        let statement = || self.files[file].statements[packed.of as usize];
        let callee =
            |statement: Statement| (statement.callee.1 > 0).then(|| wide(statement.callee));
        let kind = match packed.kind_and_pin & 0xff {
            code::CALLEE => SiteKind::Callee,
            code::PIN => SiteKind::Pin {
                element: wide(statement().element),
                callee: wide(statement().callee),
                at: packed.kind_and_pin >> 8,
            },
            code::MODEL => SiteKind::Model,
            code::ELEMENT => SiteKind::Element,
            code::NODE => SiteKind::Node,
            code::KEY => SiteKind::Key {
                element: wide(statement().element),
                callee: callee(statement()),
            },
            code::CARD_KEY => SiteKind::CardKey,
            code::FUNCTION => SiteKind::Function { func: packed.of },
            code::MODEL_OR_VALUE => SiteKind::ModelOrValue,
            _ => SiteKind::Expr,
        };
        Site {
            span: wide((packed.start, packed.len)),
            kind,
            level: packed.level as usize,
        }
    }

    /// The site of file `file` that holds byte `offset`
    pub fn site_at(&self, file: usize, offset: usize) -> Option<Site> {
        let sites = &self.files[file].sites;
        let next = sites.partition_point(|site| site.start as usize <= offset);
        let site = self.site(file, sites.get(next.checked_sub(1)?)?);
        (offset <= site.span.end()).then_some(site)
    }

    /// The sites of file `file`, in the order of the text
    pub fn sites(&self, file: usize) -> impl Iterator<Item = Site> + '_ {
        let sites = &self.files[file].sites;
        sites.iter().map(move |packed| self.site(file, packed))
    }

    /// The sites of file `file` that start in the bytes `from..to`
    pub fn sites_in(&self, file: usize, from: usize, to: usize) -> impl Iterator<Item = Site> + '_ {
        let sites = &self.files[file].sites;
        let first = sites.partition_point(|site| (site.start as usize) < from);
        let end = sites.partition_point(|site| (site.start as usize) < to);
        sites[first..end]
            .iter()
            .map(move |packed| self.site(file, packed))
    }

    /// The arguments of the `.param` function number `func`
    pub fn arguments(&self, func: u32) -> &[Span] {
        &self.functions[func as usize]
    }

    /// The values of file `file` that end in the bytes `from..to`
    pub fn values_in(&self, file: usize, from: usize, to: usize) -> &[ValueSite] {
        let values = &self.files[file].values;
        let first = values.partition_point(|value| value.end < from);
        let end = values.partition_point(|value| value.end < to);
        &values[first..end]
    }

    /// The subckts whose bodies hold level `level`, the outermost first;
    /// empty for the level of a file.
    pub fn owners(&self, level: usize) -> Vec<usize> {
        let mut owners = Vec::new();
        let mut at = Some(level);
        while let Some(level) = at {
            owners.extend(self.levels[level].owner);
            at = self.levels[level].parent;
        }
        owners.reverse();
        owners
    }

    /// The include line of file `file` on line `line` (from 1)
    pub fn include_at(&self, file: usize, line: u32) -> Option<&IncludeLine> {
        self.files[file].includes.iter().find(|i| i.line == line)
    }

    /// The definition of kind `kind` that the name `name` has for a reader
    /// in level `level`: in that level, else in the levels around it. Of
    /// several definitions in one level, the last one.
    pub fn lookup(&self, kind: DefKind, name: &str, level: usize) -> Option<usize> {
        let key = (kind, name.to_lowercase());
        let mut at = Some(level);
        while let Some(level) = at {
            if let Some(defs) = self.levels[level].names.get(&key) {
                return defs.last().copied();
            }
            at = self.levels[level].parent;
        }
        None
    }

    /// The definition of kind `kind` named `name` in level `level` itself
    pub fn lookup_here(&self, kind: DefKind, name: &str, level: usize) -> Option<usize> {
        let key = (kind, name.to_lowercase());
        self.levels[level].names.get(&key)?.last().copied()
    }

    /// The `.model` cards of the bins of `name` (`name.1`, `name.2`, …:
    /// HSPICE chooses one by the size of the device) for a reader in
    /// `level`: those of the nearest level that has one.
    pub fn lookup_bins(&self, name: &str, level: usize) -> Vec<usize> {
        let prefix = format!("{}.", name.to_lowercase());
        let is_bin = |(kind, card): &(DefKind, String)| {
            *kind == DefKind::Model
                && card
                    .strip_prefix(&prefix)
                    .is_some_and(|bin| !bin.is_empty() && bin.bytes().all(|b| b.is_ascii_digit()))
        };
        let mut at = Some(level);
        while let Some(level) = at {
            let mut bins: Vec<usize> = self.levels[level]
                .names
                .iter()
                .filter(|(key, _)| is_bin(key))
                .filter_map(|(_, defs)| defs.last().copied())
                .collect();
            if !bins.is_empty() {
                // (in the order of the text)
                bins.sort_unstable();
                return bins;
            }
            at = self.levels[level].parent;
        }
        Vec::new()
    }

    /// A definition of kind `kind` named `name`, in any level
    pub fn lookup_anywhere(&self, kind: DefKind, name: &str) -> Option<usize> {
        let key = (kind, name.to_lowercase());
        self.levels
            .iter()
            .find_map(|level| level.names.get(&key)?.last().copied())
    }

    /// The definitions of kind `kind` named `name`, one for each level
    /// that has one (of several in one level, the last one), in the order
    /// of the levels
    pub fn lookup_everywhere(&self, kind: DefKind, name: &str) -> impl Iterator<Item = usize> + '_ {
        let key = (kind, name.to_lowercase());
        self.levels
            .iter()
            .filter_map(move |level| level.names.get(&key)?.last().copied())
    }

    /// The definition whose name holds byte `offset` of file `file`
    pub fn def_at(&self, file: usize, offset: usize) -> Option<usize> {
        self.defs
            .iter()
            .position(|def| def.file == file && (def.name.start..=def.name.end()).contains(&offset))
    }
}

/// The state of [`Index::build`]
struct Build<'a> {
    parsed: &'a Parsed,
    files: &'a [DeckFile],
    index: Index,
}

impl Build<'_> {
    fn new_level(&mut self, parent: Option<usize>, owner: Option<usize>) -> usize {
        self.index.levels.push(Level {
            parent,
            owner,
            ..Level::default()
        });
        self.index.levels.len() - 1
    }

    /// Notes from `span` where the text of file `file` starts in its file
    fn seen(&mut self, file: usize, span: &Span) {
        let f = &mut self.index.files[file];
        if f.base_line.is_none() {
            let before = self.files[file].text.get(..span.start).unwrap_or_default();
            let breaks = before.matches('\n').count() as u32;
            f.base_line = Some(span.line_num.get().saturating_sub(1 + breaks));
        }
    }

    fn define(&mut self, kind: DefKind, file: usize, name: Span, level: usize) -> usize {
        self.seen(file, &name);
        let text = self.files[file]
            .text
            .get(name.start..name.end())
            .unwrap_or_default();
        let def = self.index.defs.len();
        self.index.levels[level]
            .names
            .entry((kind, text.to_lowercase()))
            .or_default()
            .push(def);
        self.index.defs.push(Def {
            kind,
            file,
            name,
            level,
            body: None,
        });
        def
    }

    /// Notes the site `span` of file `file`. A site past 4 GiB of its
    /// text, and a pin past [`MAX_PIN`], is not kept.
    fn site(&mut self, file: usize, span: Span, kind: SiteKind, level: usize) {
        self.seen(file, &span);
        let mut packed = || -> Option<Packed> {
            let (start, len) = narrow(&span)?;
            let none = (0, 0);
            let (code, shared, of, pin) = match kind {
                SiteKind::Callee => (code::CALLEE, None, 0, 0),
                SiteKind::Pin {
                    element,
                    callee,
                    at,
                } => {
                    let shared = Statement {
                        element: narrow(&element)?,
                        callee: narrow(&callee)?,
                    };
                    (code::PIN, Some(shared), 0, at)
                }
                SiteKind::Model => (code::MODEL, None, 0, 0),
                SiteKind::Element => (code::ELEMENT, None, 0, 0),
                SiteKind::Node => (code::NODE, None, 0, 0),
                SiteKind::Key { element, callee } => {
                    let shared = Statement {
                        element: narrow(&element)?,
                        callee: match callee {
                            Some(callee) => narrow(&callee)?,
                            None => none,
                        },
                    };
                    (code::KEY, Some(shared), 0, 0)
                }
                SiteKind::CardKey => (code::CARD_KEY, None, 0, 0),
                SiteKind::Expr => (code::EXPR, None, 0, 0),
                SiteKind::Function { func } => (code::FUNCTION, None, func, 0),
                SiteKind::ModelOrValue => (code::MODEL_OR_VALUE, None, 0, 0),
            };
            if pin > MAX_PIN {
                return None;
            }
            Some(Packed {
                start,
                len,
                level: u32::try_from(level).ok()?,
                of: match shared {
                    Some(shared) => self.statement(file, shared)?,
                    None => of,
                },
                kind_and_pin: code | (pin << 8),
            })
        };
        if let Some(packed) = packed() {
            self.index.files[file].sites.push(packed);
        }
    }

    /// The place of `shared` in the statements of file `file`: the last
    /// one when it is the same (the sites of a statement come one after
    /// the other), else a new one.
    fn statement(&mut self, file: usize, shared: Statement) -> Option<u32> {
        let statements = &mut self.index.files[file].statements;
        if statements.last() != Some(&shared) {
            statements.push(shared);
        }
        u32::try_from(statements.len() - 1).ok()
    }

    /// Reads file `file` into `level`.
    fn file(&mut self, file: usize, level: usize) {
        self.index.files[file].level = Some(level);
        let parsed = self.parsed;
        self.segments(&parsed.inner[file].1, file, level);
    }

    fn segments(&mut self, ast: &ASTBuilder, file: usize, level: usize) {
        let mut level = level;
        for segment in &ast.segments {
            match segment {
                Segment::Local(local) => self.local(local, file, level),
                Segment::Include { res, pos } => {
                    let target = res.get().and_then(|r| r.as_ref().ok()).map(|id| id.0);
                    if let Some(pos) = pos {
                        self.index.files[file].includes.push(IncludeLine {
                            line: pos.line_num,
                            target,
                        });
                    }
                    // (a file is read once: an include cycle ends here)
                    if let Some(target) = target
                        && self.index.files[target].level.is_none()
                    {
                        self.file(target, level);
                    }
                }
                // The statements after an `.alter` line are those of a
                // later run: they are a level of their own inside the
                // level of the file, so that a name of the first run does
                // not find what a later run defines again, and a name of
                // the block finds both.
                Segment::Alter { pos, .. } => {
                    level = self.new_level(Some(level), None);
                    if let Some(pos) = pos {
                        self.index.files[file].extents.push(Extent {
                            start: pos.start,
                            end: self.files[file].text.len(),
                            level,
                        });
                    }
                }
                Segment::Cond { .. } => {}
            }
        }
    }

    fn local(&mut self, local: &LocalAST, file: usize, level: usize) {
        for subckt in &local.subckt {
            self.subckt(subckt, file, level);
        }
        for model in &local.model {
            self.model(model, file, level);
        }
        for KeyValueBuilder { k, v } in &local.param {
            self.define(DefKind::Param, file, *k, level);
            self.value(file, v, ValueOwner::Param { name: *k });
            self.expr(file, v, level);
        }
        for function in &local.param_func {
            self.define(DefKind::Func, file, function.name, level);
            let func = self.index.functions.len() as u32;
            self.index.functions.push(function.args.clone());
            for argument in &function.args {
                self.site(file, *argument, SiteKind::Function { func }, level);
            }
            if function.body.len > 0 {
                self.site(file, function.body, SiteKind::Function { func }, level);
            }
        }
        for instance in &local.instance {
            self.instance(instance, file, level);
        }
        for name in &local.global {
            self.site(file, *name, SiteKind::Node, level);
            let text = self.files[file].text.get(name.start..name.end());
            self.index.globals.extend(text.map(str::to_lowercase));
        }
    }

    fn model(&mut self, model: &ModelBuilder, file: usize, level: usize) {
        self.define(DefKind::Model, file, model.name, level);
        for KeyValueBuilder { k, v } in &model.params {
            self.site(file, *k, SiteKind::CardKey, level);
            self.expr(file, v, level);
        }
    }

    /// Notes the value `value` as a place of names, when it is an
    /// expression.
    fn expr(&mut self, file: usize, value: &ValueBuilder, level: usize) {
        if let ValueBuilder::Expr(span) = value
            && span.len > 0
        {
            self.site(file, *span, SiteKind::Expr, level);
        }
    }

    fn subckt(&mut self, subckt: &SubcktBuilder, file: usize, level: usize) {
        let def = self.define(DefKind::Subckt, file, subckt.name, level);
        let body = self.new_level(Some(level), Some(def));
        let ports = subckt
            .ports
            .iter()
            .map(|port| self.define(DefKind::Port, file, *port, body))
            .collect();
        for KeyValueBuilder { k, v } in &subckt.params {
            self.define(DefKind::Param, file, *k, body);
            // (a default is read where the subckt is written)
            self.expr(file, v, level);
        }
        self.index.defs[def].body = Some(Body {
            level: body,
            ports,
            text: subckt.text,
        });
        self.index.files[file].extents.push(Extent {
            start: subckt.text.start,
            end: subckt.text.end(),
            level: body,
        });
        self.segments(&subckt.ast, file, body);
    }

    /// Notes the value `value` of `owner`, when it is an expression.
    fn value(&mut self, file: usize, value: &ValueBuilder, owner: ValueOwner) {
        let ValueBuilder::Expr(span) = value else {
            return;
        };
        // (the span of a quoted text is the text in the quotes)
        let text = self.files[file].text.as_bytes();
        let quoted = matches!(text.get(span.end()), Some(b'\'' | b'"'));
        self.index.files[file].values.push(ValueSite {
            end: span.end() + usize::from(quoted),
            owner,
        });
    }

    /// Notes the words of the element line `instance` by what the parser
    /// read them as: its name, its nodes, its model, the keys and the
    /// values of its parameters.
    fn instance(&mut self, instance: &InstanceBuilder, file: usize, level: usize) {
        let element = instance.name;
        self.site(file, element, SiteKind::Element, level);
        let mut nodes: Vec<Span> = Vec::new();
        let mut values: Vec<&ValueBuilder> = Vec::new();
        let mut model = None;
        let mut callee = None;
        let params: &[KeyValueBuilder] = match &instance.ctx {
            InstanceCtxBuilder::Subckt(x) => {
                self.site(file, x.cktname, SiteKind::Callee, level);
                for (at, node) in x.nodes.iter().enumerate() {
                    let kind = SiteKind::Pin {
                        element,
                        callee: x.cktname,
                        at: at as u32,
                    };
                    self.site(file, *node, kind, level);
                }
                callee = Some(x.cktname);
                &x.params
            }
            InstanceCtxBuilder::MOSFET(m) => {
                nodes.extend([m.nd, m.ng, m.ns]);
                nodes.extend(m.nb);
                nodes.extend(&m.extra_nodes);
                model = Some(m.mname);
                values.extend(m.positional.iter().map(|(_, v)| v));
                &m.params
            }
            InstanceCtxBuilder::BJT(q) => {
                nodes.extend([q.nc, q.nb, q.ne]);
                nodes.extend(q.ns);
                model = Some(q.mname);
                values.extend(q.positional.iter().map(|(_, v)| v));
                &q.params
            }
            InstanceCtxBuilder::Diode(d) => {
                nodes.extend([d.nplus, d.nminus]);
                model = Some(d.mname);
                values.extend(d.positional.iter().map(|(_, v)| v));
                &d.params
            }
            InstanceCtxBuilder::Resistor(r)
            | InstanceCtxBuilder::Capacitor(r)
            | InstanceCtxBuilder::Inductor(r) => {
                nodes.extend([r.n1, r.n2]);
                model = r.model;
                if let Some(value) = &r.value {
                    let key = ValueKey::Main;
                    self.value(file, value, ValueOwner::Element { element, key });
                    match value {
                        ValueBuilder::Expr(span) if model.is_none() && span.len > 0 => {
                            self.site(file, *span, SiteKind::ModelOrValue, level);
                        }
                        _ => values.push(value),
                    }
                }
                values.extend(r.positional.iter().map(|(_, v)| v));
                &r.params
            }
            InstanceCtxBuilder::Voltage(v) => {
                nodes.extend([v.n1, v.n2]);
                self.source(file, &v.source, level)
            }
            InstanceCtxBuilder::Current(i) => {
                nodes.extend([i.n1, i.n2]);
                self.source(file, &i.source, level)
            }
            InstanceCtxBuilder::ControlledSource(e) => {
                nodes.extend([e.n1, e.n2]);
                nodes.extend(
                    e.ctrl_nodes
                        .iter()
                        .flat_map(|(plus, minus)| [*plus, *minus]),
                );
                values.extend(&e.coeffs);
                &e.params
            }
            InstanceCtxBuilder::Unknown {
                nodes: words,
                params,
                ..
            } => {
                nodes.extend(words);
                params
            }
            InstanceCtxBuilder::MutualInductor(k) => &k.params,
        };
        for node in nodes {
            self.site(file, node, SiteKind::Node, level);
        }
        if let Some(model) = model {
            self.site(file, model, SiteKind::Model, level);
        }
        for value in values {
            self.expr(file, value, level);
        }
        for KeyValueBuilder { k, v } in params {
            self.site(file, *k, SiteKind::Key { element, callee }, level);
            let key = ValueKey::Named(*k);
            self.value(file, v, ValueOwner::Element { element, key });
            self.expr(file, v, level);
        }
    }

    /// Notes the values of the source of a V or I line, and gives its
    /// `key=value` parameters.
    fn source<'s>(
        &mut self,
        file: usize,
        source: &'s SourceBuilder,
        level: usize,
    ) -> &'s [KeyValueBuilder] {
        for (_, value) in [&source.dc, &source.ac_mag, &source.ac_phase]
            .into_iter()
            .flatten()
        {
            self.expr(file, value, level);
        }
        // (the arguments of a transient function: `PWL(0 0 1n vdd)`)
        if let Some(function) = &source.func
            && function.args.len > 0
        {
            self.site(file, function.args, SiteKind::Expr, level);
        }
        &source.params
    }
}
