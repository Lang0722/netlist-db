//! The call tree of a deck: the subckts that a subckt, or the top level
//! of a file, instantiates with its `X` lines, and the ones that
//! instantiate it. The editor shows it as a call hierarchy.
//!
//! An `X` line calls the subckt that its name has at the line, as "go to
//! definition" finds it.
//!
//! The calls of a cell are listed by cell (one entry for each subckt,
//! with the number of its `X` lines) or by line (one entry for each `X`
//! line, with its name): [`Listing`].
use crate::{
    deck::{Deck, Place},
    index::{DefKind, Site, SiteKind},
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

/// How the `X` lines of an answer are listed
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Listing {
    /// One entry for each cell, with the number of the lines (`inv ×2`)
    ByCell,
    /// One entry for each line, by its name (`x1 inv`)
    ByLine,
}

/// What an entry of the call tree stands for
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Stands {
    Cell(Cell),
    /// An `X` line, which the entry names. Below it is what the subckt
    /// that it calls instantiates; above it, what instantiates the cell
    /// that holds it ([`line_cell`]).
    Line,
    /// No cell: a name that no subckt has, and the count of the entries
    /// that are left out
    Nothing,
}

/// An entry of the call tree: `range` is its whole text and `selection`
/// its name, both in file `file` of the deck.
#[derive(Debug, Clone)]
pub struct Item {
    pub stands: Stands,
    pub name: String,
    /// The ports of a subckt, "top level"; in a list of calls by cell,
    /// the number of the `X` lines (`×3`); of an `X` line, the subckt
    /// that it calls (`inv`) or the cell that holds it (`in buf`)
    pub detail: String,
    pub file: usize,
    pub range: Span,
    pub selection: Span,
}

/// The `X` lines between a cell and another one
#[derive(Debug, Clone)]
pub struct Call {
    /// The other cell, or the `X` line
    pub item: Item,
    /// Where the `X` lines are, in the file of the entry that holds
    /// them: by cell, their subckt names, at most [`MAX_LINES`]; by line,
    /// the name of the line
    pub lines: Vec<Span>,
}

/// An `X` line of file `file`
struct XLine {
    file: usize,
    /// Its name (`x1`)
    name: Span,
    /// The name of the subckt that it calls
    callee: Span,
    level: usize,
}

/// The `X` lines of `sites`, which are of file `file`
fn x_lines_in(file: usize, sites: impl Iterator<Item = Site>) -> impl Iterator<Item = XLine> {
    sites.filter_map(move |site| match site.kind {
        SiteKind::Callee { element } => Some(XLine {
            file,
            name: element,
            callee: site.span,
            level: site.level,
        }),
        _ => None,
    })
}

/// The `X` lines of `deck`, in the order of its files and of their texts
fn x_lines(deck: &Deck) -> impl Iterator<Item = XLine> + '_ {
    (0..deck.files.len()).flat_map(move |file| x_lines_in(file, deck.index.sites(file)))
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

/// The name of `cell`: that of its subckt; for a top level, that of its
/// file, with its section
fn name_of(deck: &Deck, cell: Cell) -> String {
    match cell {
        Cell::Subckt { def } => {
            let d = &deck.index.defs[def];
            deck.text(d.file, &d.name).to_owned()
        }
        Cell::TopLevel { file } => {
            let f = &deck.files[file];
            let name = f.path.file_name().unwrap_or_default().to_string_lossy();
            match &f.section {
                Some(section) => format!("{name} ({section})"),
                None => name.into_owned(),
            }
        }
    }
}

/// The entry of `cell`
pub fn item(deck: &Deck, cell: Cell) -> Item {
    let name = name_of(deck, cell);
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
                stands: Stands::Cell(cell),
                name,
                detail: ports.join(" "),
                file: d.file,
                range: d.body.as_ref().map_or(d.name, |body| body.text),
                selection: d.name,
            }
        }
        Cell::TopLevel { file } => {
            let line = deck.index.base_line(file) + 1;
            Item {
                stands: Stands::Cell(cell),
                name,
                detail: "top level".to_owned(),
                file,
                range: Span::new(0, deck.files[file].text.len(), line),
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

/// The entry of `line`, with what `detail` says of it: its text is the
/// line from its name to its subckt name. (It is at its line, not at
/// the subckt: a view of an editor that knows its entries by their texts
/// shows one of two lines of the same subckt.)
fn line_item(deck: &Deck, line: &XLine, detail: String) -> Item {
    Item {
        stands: Stands::Line,
        name: deck.text(line.file, &line.name).to_owned(),
        detail,
        file: line.file,
        range: Span::new(line.name.start, line.callee.end(), 1),
        selection: line.name,
    }
}

/// The cell whose calls the entry of the `X` line named at `place` has:
/// `down`, the subckt that the line calls (`None`: no subckt has the
/// name); else the cell that holds the line. `None` when no `X` line is
/// named there.
pub fn line_cell(deck: &Deck, place: Place, down: bool) -> Option<Option<Cell>> {
    // the subckt name of a line is the first one after its name
    let end = deck.files[place.file].text.len();
    let after = deck.index.sites_in(place.file, place.offset, end);
    let line = x_lines_in(place.file, after)
        .next()
        .filter(|line| line.name.start == place.offset)?;
    Some(if down {
        let def = callee(deck, deck.text(line.file, &line.callee), line.level);
        def.map(|def| Cell::Subckt { def })
    } else {
        Some(cell_of(&owners(deck), line.file, line.level))
    })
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

/// The entry that counts the `more` entries that an answer about `from`
/// leaves out
fn rest(more: usize, from: &Item) -> Call {
    Call {
        item: Item {
            stands: Stands::Nothing,
            name: format!("… {more} more"),
            detail: String::new(),
            file: from.file,
            range: from.selection,
            selection: from.selection,
        },
        lines: Vec::new(),
    }
}

/// The calls that `call` makes of `found` (`X` lines, or groups of
/// them): at most [`MAX_CALLS`] of them and then the count of the rest,
/// as an entry at `from`
fn limited<T>(found: impl Iterator<Item = T>, call: impl Fn(T) -> Call, from: &Item) -> Vec<Call> {
    let mut found = found;
    let mut calls: Vec<Call> = found.by_ref().take(MAX_CALLS).map(call).collect();
    let more = found.count();
    if more > 0 {
        calls.push(rest(more, from));
    }
    calls
}

/// What the `X` lines of `cell` call. By cell: one entry for each subckt,
/// in the order of the first line that calls it, and one for each name
/// that no subckt has. By line: one entry for each line. The lines of
/// file `holder`, the file of the entry that is asked about, are listed.
pub fn outgoing(deck: &Deck, cell: Cell, holder: usize, listing: Listing) -> Vec<Call> {
    let owners = owners(deck);
    let from = item(deck, cell);
    let lines = x_lines(deck).filter(|line| cell_of(&owners, line.file, line.level) == cell);
    if listing == Listing::ByLine {
        let call = |line: XLine| {
            let name = deck.text(line.file, &line.callee);
            let detail = match callee(deck, name, line.level) {
                Some(def) => name_of(deck, Cell::Subckt { def }),
                None => format!("{name}, no definition"),
            };
            Call {
                item: line_item(deck, &line, detail),
                lines: Vec::from_iter((line.file == holder).then_some(line.name)),
            }
        };
        return limited(lines, call, &from);
    }
    // by the definition, else by the name in lowercase
    let mut groups: Groups<Result<usize, String>> = Groups::new();
    let mut first: HashMap<String, (usize, Span)> = HashMap::new();
    for line in lines {
        let name = deck.text(line.file, &line.callee);
        let key = callee(deck, name, line.level).ok_or_else(|| name.to_lowercase());
        if let Err(name) = &key {
            first
                .entry(name.clone())
                .or_insert((line.file, line.callee));
        }
        groups.add(key, line.callee, line.file == holder);
    }
    let call = |(key, lines, count): (Result<usize, String>, Vec<Span>, usize)| {
        let item = match key {
            Ok(def) => Item {
                detail: format!("×{count}"),
                ..item(deck, Cell::Subckt { def })
            },
            Err(name) => {
                let (file, span) = first[&name];
                Item {
                    stands: Stands::Nothing,
                    name: deck.text(file, &span).to_owned(),
                    detail: format!("×{count}, no definition"),
                    file,
                    range: span,
                    selection: span,
                }
            }
        };
        Call { item, lines }
    };
    limited(groups.found.into_iter(), call, &from)
}

/// What calls `cell`. By cell: one entry for each subckt, and for the top
/// level of each file, that has an `X` line of it. By line: one entry
/// for each such line. Nothing calls a top level.
pub fn incoming(deck: &Deck, cell: Cell, listing: Listing) -> Vec<Call> {
    let Cell::Subckt { def } = cell else {
        return Vec::new();
    };
    let owners = owners(deck);
    let to = item(deck, cell);
    let lines = x_lines(deck).filter(|line| {
        deck.text(line.file, &line.callee)
            .eq_ignore_ascii_case(&to.name)
            && callee(deck, &to.name, line.level) == Some(def)
    });
    if listing == Listing::ByLine {
        let call = |line: XLine| {
            let caller = cell_of(&owners, line.file, line.level);
            Call {
                item: line_item(deck, &line, format!("in {}", name_of(deck, caller))),
                lines: vec![line.name],
            }
        };
        return limited(lines, call, &to);
    }
    let mut groups: Groups<Cell> = Groups::new();
    for line in lines {
        let caller = cell_of(&owners, line.file, line.level);
        let listed = match caller {
            Cell::TopLevel { .. } => true,
            Cell::Subckt { def } => deck.index.defs[def].file == line.file,
        };
        groups.add(caller, line.callee, listed);
    }
    let call = |(caller, lines, count): (Cell, Vec<Span>, usize)| Call {
        item: Item {
            detail: format!("×{count}"),
            ..item(deck, caller)
        },
        lines,
    };
    limited(groups.found.into_iter(), call, &to)
}
