//! The outline of a document: its subckts with what they hold, its
//! models, parameters and elements, and its `.lib` sections. The engine
//! lists the entries (`cpp/src/editor/outline.h`); here they get their
//! texts and their tree.
use crate::{deck::Deck, index::Index};
use netlist_query::editor::{self, Span, symbol_kind};
use std::path::Path;

/// What an entry of the outline is
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum SymbolKind {
    Subckt,
    /// A `.lib` section
    Section,
    Model,
    Param,
    Func,
    /// An `X` line
    Instance,
    /// Any other element
    Device,
}

/// An entry of the outline: `range` is its whole text and `selection` its
/// name, both in file `file` of the deck.
#[derive(Debug, Clone)]
pub struct Symbol {
    pub name: String,
    /// The ports of a subckt, the subckt of an `X` line, the model of a
    /// device
    pub detail: String,
    pub kind: SymbolKind,
    pub file: usize,
    pub range: Span,
    pub selection: Span,
    pub children: Vec<Symbol>,
}

/// The outline of the document `path` of `deck`: of its whole file, then
/// of each of its `.lib` sections that holds something, in the order of
/// the text.
pub fn document_symbols(deck: &Deck, path: &Path) -> Vec<Symbol> {
    let entries = deck.document().symbols();
    let mut files: Vec<usize> = deck.files_of(path).collect();
    files.sort_by_key(|file| deck.index.base_line(*file));
    let mut outline = Vec::new();
    for file in files {
        // (the entries are in the order of the files)
        let first = entries.partition_point(|entry| (entry.file as usize) < file);
        let end = entries.partition_point(|entry| entry.file as usize <= file);
        let children = level_symbols(deck, &entries[first..end], &mut 0, 0);
        match &deck.files[file].section {
            None => outline.extend(children),
            Some(_) if children.is_empty() => {}
            Some(section) => outline.push(Symbol {
                name: format!("lib {section}"),
                detail: String::new(),
                kind: SymbolKind::Section,
                file,
                range: Span::new(0, deck.files[file].text.len()),
                selection: Span::new(0, 0),
                children,
            }),
        }
    }
    outline
}

/// The entries of `entries` from number `at` on that are `depth` deep,
/// each with the entries inside it, which follow it; `at` moves past
/// them.
fn level_symbols(
    deck: &Deck,
    entries: &[editor::Symbol],
    at: &mut usize,
    depth: u32,
) -> Vec<Symbol> {
    let mut symbols = Vec::new();
    while let Some(entry) = entries.get(*at).filter(|entry| entry.depth == depth) {
        *at += 1;
        let mut symbol = symbol(deck, entry);
        symbol.children = level_symbols(deck, entries, at, depth + 1);
        symbols.push(symbol);
    }
    symbols
}

/// The entry `entry` with its texts: what the outline says of it is the
/// ports of a subckt, the subckt of an `X` line, the model of a device.
fn symbol(deck: &Deck, entry: &editor::Symbol) -> Symbol {
    let file = entry.file as usize;
    let text = |span: &Span| deck.text(file, span).to_owned();
    let (kind, name, detail) = match entry.kind {
        symbol_kind::SUBCKT => {
            let ports = ports(deck, &deck.index, entry.of as usize);
            (SymbolKind::Subckt, text(&entry.name), ports)
        }
        symbol_kind::MODEL => (SymbolKind::Model, text(&entry.name), "model".to_owned()),
        symbol_kind::PARAM => (SymbolKind::Param, text(&entry.name), "param".to_owned()),
        symbol_kind::FUNC => (SymbolKind::Func, text(&entry.name), "function".to_owned()),
        symbol_kind::INSTANCE => (SymbolKind::Instance, text(&entry.name), text(&entry.detail)),
        // (the entries that the outline leaves out, counted)
        symbol_kind::MORE => (
            SymbolKind::Device,
            format!("… {} more", entry.of),
            String::new(),
        ),
        _ => (SymbolKind::Device, text(&entry.name), text(&entry.detail)),
    };
    Symbol {
        name,
        detail,
        kind,
        file,
        range: entry.range,
        selection: entry.name,
        children: Vec::new(),
    }
}

/// The names of the ports of the subckt of definition `def`
fn ports(deck: &Deck, index: &Index, def: usize) -> String {
    let ports = index.defs.get(def).and_then(|def| def.body.as_ref());
    let names: Vec<&str> = ports
        .iter()
        .flat_map(|body| &body.ports)
        .map(|port| deck.text(index.defs[*port].file, &index.defs[*port].name))
        .collect();
    names.join(" ")
}
