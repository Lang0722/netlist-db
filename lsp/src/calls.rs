//! The call tree of a deck: the subckts that a subckt, or the top level
//! of a file, instantiates with its `X` lines, and the ones that
//! instantiate it. The editor shows it as a call hierarchy.
//!
//! An `X` line calls the subckt that its name has at the line, as "go to
//! definition" finds it.
use crate::{
    deck::{Deck, Place},
    index::{DefKind, SiteKind},
    resolve::{Asked, asked, find},
};
use netlist_db::Span;
use std::collections::HashMap;

/// The most cells that one answer lists; the rest are counted in a last
/// entry.
pub const MAX_CALLS: usize = 2000;

/// The most `X` lines that an answer lists for one cell (their count is
/// in the detail of the entry)
pub const MAX_LINES: usize = 1000;

/// What holds `X` lines, and what they call
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub enum Cell {
    /// The statements of file `file` of the deck that are in no subckt
    TopLevel { file: usize },
    /// The subckt of the definition `def` of the index
    Subckt { def: usize },
}

/// An entry of the call tree: `range` is its whole text and `selection`
/// its name, both in file `file` of the deck.
#[derive(Debug, Clone)]
pub struct Item {
    /// `None` for an entry that stands for no cell: a name that no
    /// subckt has, and the count of the cells that are left out
    pub cell: Option<Cell>,
    pub name: String,
    /// The ports of a subckt, "top level"; in a list of calls, the
    /// number of the `X` lines (`×3`)
    pub detail: String,
    pub file: usize,
    pub range: Span,
    pub selection: Span,
}

/// The `X` lines between a cell and another one
#[derive(Debug, Clone)]
pub struct Call {
    /// The other cell
    pub item: Item,
    /// The subckt names of the `X` lines, in the file of the cell that
    /// holds them: at most [`MAX_LINES`]
    pub lines: Vec<Span>,
}

/// The cell that holds the lines of level `level` of file `file`: the
/// innermost subckt around the level, else the top level of the file.
fn cell_of(owners: &[Option<usize>], file: usize, level: usize) -> Cell {
    match owners[level] {
        Some(def) => Cell::Subckt { def },
        None => Cell::TopLevel { file },
    }
}

/// For each level of `deck`, the innermost subckt whose body holds it
fn owners(deck: &Deck) -> Vec<Option<usize>> {
    let levels = &deck.index.levels;
    (0..levels.len())
        .map(|level| {
            let mut at = Some(level);
            while let Some(level) = at {
                if let Some(owner) = levels[level].owner {
                    return Some(owner);
                }
                at = levels[level].parent;
            }
            None
        })
        .collect()
}

/// The entry of `cell`
pub fn item(deck: &Deck, cell: Cell) -> Item {
    match cell {
        Cell::Subckt { def } => {
            let d = &deck.index.defs[def];
            let ports: Vec<&str> = d
                .body
                .iter()
                .flat_map(|body| &body.ports)
                .map(|port| {
                    let port = &deck.index.defs[*port];
                    deck.text(port.file, &port.name)
                })
                .collect();
            Item {
                cell: Some(cell),
                name: deck.text(d.file, &d.name).to_owned(),
                detail: ports.join(" "),
                file: d.file,
                range: d.body.as_ref().map_or(d.name, |body| body.text),
                selection: d.name,
            }
        }
        Cell::TopLevel { file } => {
            let f = &deck.files[file];
            let line = deck.index.base_line(file) + 1;
            let name = f.path.file_name().unwrap_or_default().to_string_lossy();
            Item {
                cell: Some(cell),
                name: match &f.section {
                    Some(section) => format!("{name} ({section})"),
                    None => name.into_owned(),
                },
                detail: "top level".to_owned(),
                file,
                range: Span::new(0, f.text.len(), line),
                selection: Span::new(0, 0, line),
            }
        }
    }
}

/// The subckt that the `X` line whose subckt name is `name`, in level
/// `level`, calls
fn callee(deck: &Deck, name: &str, level: usize) -> Option<usize> {
    let asked = Asked::Name {
        name: name.to_owned(),
        kinds: vec![DefKind::Subckt],
        level: Some(level),
    };
    find(deck, &asked, true)?.def
}

/// The entry of the tree for `place`: the subckt that the word there
/// names (on an `X` line, in a `.subckt` or an `.ends` line); else the
/// cell that holds the place.
pub fn item_at(deck: &Deck, place: Place) -> Option<Item> {
    let named = asked(deck, place)
        .filter(|a| matches!(a, Asked::Name { kinds, .. } if kinds.contains(&DefKind::Subckt)))
        .and_then(|a| find(deck, &a, true)?.def)
        .filter(|def| deck.index.defs[*def].kind == DefKind::Subckt);
    let cell = match named {
        Some(def) => Cell::Subckt { def },
        None => {
            let level = deck.index.level_at(place.file, place.offset)?;
            cell_of(&owners(deck), place.file, level)
        }
    };
    Some(item(deck, cell))
}

/// The `X` lines of a deck, by what [`group`] puts together
struct Groups<K> {
    /// The keys in the order of the text, each with the names of its
    /// lines (at most [`MAX_LINES`]) and their count
    found: Vec<(K, Vec<Span>, usize)>,
    at: HashMap<K, usize>,
}

impl<K: Clone + Eq + std::hash::Hash> Groups<K> {
    fn new() -> Self {
        Self {
            found: Vec::new(),
            at: HashMap::new(),
        }
    }

    /// One more line of `key`; `listed`: its name is in the file of the
    /// cell that holds the lines of the answer.
    fn add(&mut self, key: K, name: Span, listed: bool) {
        let at = *self.at.entry(key.clone()).or_insert_with(|| {
            self.found.push((key, Vec::new(), 0));
            self.found.len() - 1
        });
        let (_, lines, count) = &mut self.found[at];
        *count += 1;
        if listed && lines.len() < MAX_LINES {
            lines.push(name);
        }
    }
}

/// `calls`, at most [`MAX_CALLS`] of them and then the count of the
/// rest, as an entry at `from`
fn limited(mut calls: Vec<Call>, from: &Item) -> Vec<Call> {
    if calls.len() > MAX_CALLS {
        let more = calls.len() - MAX_CALLS;
        calls.truncate(MAX_CALLS);
        calls.push(Call {
            item: Item {
                cell: None,
                name: format!("… {more} more"),
                detail: String::new(),
                file: from.file,
                range: from.selection,
                selection: from.selection,
            },
            lines: Vec::new(),
        });
    }
    calls
}

/// What the `X` lines of `cell` call: one entry for each subckt, in the
/// order of the first line that calls it, and one for each name that no
/// subckt has.
pub fn outgoing(deck: &Deck, cell: Cell) -> Vec<Call> {
    let owners = owners(deck);
    let from = item(deck, cell);
    // by the definition, else by the name in lowercase
    let mut groups: Groups<Result<usize, String>> = Groups::new();
    let mut first: HashMap<String, (usize, Span)> = HashMap::new();
    for file in 0..deck.files.len() {
        for site in deck.index.sites(file) {
            if !matches!(site.kind, SiteKind::Callee) || cell_of(&owners, file, site.level) != cell
            {
                continue;
            }
            let name = deck.text(file, &site.span);
            let key = callee(deck, name, site.level).ok_or_else(|| name.to_lowercase());
            if let Err(name) = &key {
                first.entry(name.clone()).or_insert((file, site.span));
            }
            groups.add(key, site.span, file == from.file);
        }
    }
    let calls = groups
        .found
        .into_iter()
        .map(|(key, lines, count)| {
            let item = match key {
                Ok(def) => Item {
                    detail: format!("×{count}"),
                    ..item(deck, Cell::Subckt { def })
                },
                Err(name) => {
                    let (file, span) = first[&name];
                    Item {
                        cell: None,
                        name: deck.text(file, &span).to_owned(),
                        detail: format!("×{count}, no definition"),
                        file,
                        range: span,
                        selection: span,
                    }
                }
            };
            Call { item, lines }
        })
        .collect();
    limited(calls, &from)
}

/// What calls `cell`: one entry for each subckt, and for the top level of
/// each file, that has an `X` line of it. Nothing calls a top level.
pub fn incoming(deck: &Deck, cell: Cell) -> Vec<Call> {
    let Cell::Subckt { def } = cell else {
        return Vec::new();
    };
    let owners = owners(deck);
    let to = item(deck, cell);
    let mut groups: Groups<Cell> = Groups::new();
    for file in 0..deck.files.len() {
        for site in deck.index.sites(file) {
            if matches!(site.kind, SiteKind::Callee)
                && deck.text(file, &site.span).eq_ignore_ascii_case(&to.name)
                && callee(deck, &to.name, site.level) == Some(def)
            {
                let caller = cell_of(&owners, file, site.level);
                let listed = match caller {
                    Cell::TopLevel { .. } => true,
                    Cell::Subckt { def } => deck.index.defs[def].file == file,
                };
                groups.add(caller, site.span, listed);
            }
        }
    }
    let calls = groups
        .found
        .into_iter()
        .map(|(caller, lines, count)| Call {
            item: Item {
                detail: format!("×{count}"),
                ..item(deck, caller)
            },
            lines,
        })
        .collect();
    limited(calls, &to)
}
