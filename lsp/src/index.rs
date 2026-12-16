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
//!
//! The engine reads the names from its parse (`cpp/src/editor/names.h`)
//! and keeps them as tables. The index reads those tables in place: the
//! sites of a file are one for nearly every word, 20 bytes each. What it
//! keeps of its own is small: the definitions, and for each level its
//! names.
use netlist_query::editor::{self, Document, NONE, Span, def_kind, site_kind, value_owner};
use std::{
    collections::{HashMap, HashSet},
    sync::Arc,
};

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
    /// The subckt name of the `X` line named `element`
    Callee { element: Span },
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

/// A place of a file that names a definition
#[derive(Debug, Clone, Copy)]
pub struct Site {
    pub span: Span,
    pub kind: SiteKind,
    /// The level that holds the line
    pub level: usize,
}

/// An include line and the file it reads
#[derive(Debug, Clone, Copy)]
pub struct IncludeLine {
    /// The line, from 1
    pub line: u32,
    /// The file (or section) read, by its number in the deck; `None` when
    /// it could not be read
    pub target: Option<usize>,
}

/// A number of the engine's tables, where [`NONE`] is none
fn some(number: u32) -> Option<usize> {
    (number != NONE).then_some(number as usize)
}

/// The text of `len` bytes at `start`
fn wide(start: u32, len: u32) -> Span {
    Span {
        start: start as usize,
        len: len as usize,
    }
}

#[derive(Debug)]
pub struct Index {
    pub levels: Vec<Level>,
    pub defs: Vec<Def>,
    /// The names of the `.global` statements of the deck, in lowercase
    globals: HashSet<String>,
    /// The parse of the engine, with the tables of each file
    document: Arc<Document>,
}

impl Index {
    /// The index of the names of `document`.
    pub fn new(document: Arc<Document>) -> Index {
        let mut levels: Vec<Level> = document
            .levels()
            .iter()
            .map(|level| Level {
                parent: some(level.parent),
                owner: some(level.owner),
                names: HashMap::new(),
            })
            .collect();
        let mut defs = Vec::with_capacity(document.defs().len());
        for (def, d) in document.defs().iter().enumerate() {
            let kind = match d.kind {
                def_kind::SUBCKT => DefKind::Subckt,
                def_kind::MODEL => DefKind::Model,
                def_kind::PARAM => DefKind::Param,
                def_kind::FUNC => DefKind::Func,
                _ => DefKind::Port,
            };
            let (file, level) = (d.file as usize, d.level as usize);
            let name = document.file(file).text().get(d.name.start..d.name.end());
            levels[level]
                .names
                .entry((kind, name.unwrap_or_default().to_lowercase()))
                .or_default()
                .push(def);
            defs.push(Def {
                kind,
                file,
                name: d.name,
                level,
                // (the ports of a subckt are the definitions after it)
                body: some(d.body).map(|body| Body {
                    level: body,
                    ports: (def + 1..=def + d.ports as usize).collect(),
                    text: d.text,
                }),
            });
        }
        let globals = document
            .globals()
            .iter()
            .filter_map(|place| {
                let (start, end) = (place.start as usize, (place.start + place.len) as usize);
                let text = document.file(place.file as usize).text();
                Some(text.get(start..end)?.to_lowercase())
            })
            .collect();
        Index {
            levels,
            defs,
            globals,
            document,
        }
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
        self.document.file(file).title()
    }

    /// The number of lines of its file before the text of file `file`
    pub fn base_line(&self, file: usize) -> u32 {
        self.document.file(file).base_line()
    }

    /// The level of byte `offset` of file `file`: the innermost subckt
    /// body that holds it, else the level that the file was read into.
    pub fn level_at(&self, file: usize, offset: usize) -> Option<usize> {
        let f = self.document.file(file);
        f.extents()
            .iter()
            .filter(|e| (e.start..e.end).contains(&offset))
            .min_by_key(|e| e.end - e.start)
            .map(|e| e.level as usize)
            .or(f.level())
    }

    /// The site that `packed` of file `file` stands for
    fn site(&self, file: usize, packed: &editor::Site) -> Site {
        let statement = || self.document.file(file).statements()[packed.of as usize];
        let element = |s: editor::Statement| wide(s.element_start, s.element_len);
        let callee = |s: editor::Statement| wide(s.callee_start, s.callee_len);
        let kind = match packed.kind_and_pin & 0xff {
            site_kind::CALLEE => SiteKind::Callee {
                element: element(statement()),
            },
            site_kind::PIN => SiteKind::Pin {
                element: element(statement()),
                callee: callee(statement()),
                at: packed.kind_and_pin >> 8,
            },
            site_kind::MODEL => SiteKind::Model,
            site_kind::ELEMENT => SiteKind::Element,
            site_kind::NODE => SiteKind::Node,
            site_kind::KEY => SiteKind::Key {
                element: element(statement()),
                // (a length of 0: the line calls no subckt)
                callee: Some(callee(statement())).filter(|callee| callee.len > 0),
            },
            site_kind::CARD_KEY => SiteKind::CardKey,
            site_kind::FUNCTION => SiteKind::Function { func: packed.of },
            site_kind::MODEL_OR_VALUE => SiteKind::ModelOrValue,
            _ => SiteKind::Expr,
        };
        Site {
            span: wide(packed.start, packed.len),
            kind,
            level: packed.level as usize,
        }
    }

    /// The site of file `file` that holds byte `offset`
    pub fn site_at(&self, file: usize, offset: usize) -> Option<Site> {
        let sites = self.document.file(file).sites();
        let next = sites.partition_point(|site| site.start as usize <= offset);
        let site = self.site(file, sites.get(next.checked_sub(1)?)?);
        (offset <= site.span.end()).then_some(site)
    }

    /// The sites of file `file`, in the order of the text
    pub fn sites(&self, file: usize) -> impl Iterator<Item = Site> + '_ {
        let sites = self.document.file(file).sites();
        sites.iter().map(move |packed| self.site(file, packed))
    }

    /// The sites of file `file` that start in the bytes `from..to`
    pub fn sites_in(&self, file: usize, from: usize, to: usize) -> impl Iterator<Item = Site> + '_ {
        let sites = self.document.file(file).sites();
        let first = sites.partition_point(|site| (site.start as usize) < from);
        let end = sites.partition_point(|site| (site.start as usize) < to);
        sites[first..end]
            .iter()
            .map(move |packed| self.site(file, packed))
    }

    /// The arguments of the `.param` function number `func`
    pub fn arguments(&self, func: u32) -> &[Span] {
        self.document.arguments(func)
    }

    /// The values of file `file` that end in the bytes `from..to`
    pub fn values_in(
        &self,
        file: usize,
        from: usize,
        to: usize,
    ) -> impl Iterator<Item = ValueSite> + '_ {
        let values = self.document.file(file).values();
        let first = values.partition_point(|value| (value.end as usize) < from);
        let end = values.partition_point(|value| (value.end as usize) < to);
        values[first..end].iter().map(|value| {
            let owner = wide(value.owner_start, value.owner_len);
            let key = wide(value.key_start, value.key_len);
            ValueSite {
                end: value.end as usize,
                owner: match value.owner_kind {
                    value_owner::PARAM => ValueOwner::Param { name: owner },
                    value_owner::ELEMENT => ValueOwner::Element {
                        element: owner,
                        key: ValueKey::Main,
                    },
                    _ => ValueOwner::Element {
                        element: owner,
                        key: ValueKey::Named(key),
                    },
                },
            }
        })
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
    pub fn include_at(&self, file: usize, line: u32) -> Option<IncludeLine> {
        let includes = self.document.file(file).includes();
        let include = includes.iter().find(|i| i.line == line)?;
        Some(IncludeLine {
            line: include.line,
            target: some(include.target),
        })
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

    /// The definition whose name holds byte `offset` of file `file`
    pub fn def_at(&self, file: usize, offset: usize) -> Option<usize> {
        self.defs
            .iter()
            .position(|def| def.file == file && (def.name.start..=def.name.end()).contains(&offset))
    }
}
