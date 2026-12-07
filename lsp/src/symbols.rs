//! The outline of a document: its subckts with what they hold, its
//! models, parameters and elements, and its `.lib` sections.
use crate::deck::Deck;
use netlist_db::{
    Parsed, Span,
    instance::{InstanceBuilder, InstanceCtxBuilder},
    parse_tree::{ASTBuilder, Segment},
};
use std::path::Path;

/// The most entries of an outline that are not subckts (a deck of a
/// million devices would give an outline that no editor shows). Every
/// subckt is listed; where the entries end, each level counts the rest in
/// one last entry.
const MAX_ELEMENTS: usize = 20_000;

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

/// The outline of the document `path` of `deck`, whose parse is `parsed`.
pub fn document_symbols(deck: &Deck, parsed: &Parsed, path: &Path) -> Vec<Symbol> {
    let mut outline = Vec::new();
    let mut budget = MAX_ELEMENTS;
    for file in deck.files_of(path) {
        let ast = &parsed.inner[file].1;
        let children = level_symbols(deck, file, ast, &mut budget);
        match &deck.files[file].section {
            None => outline.extend(children),
            Some(_) if children.is_empty() => {}
            Some(section) => {
                let line = deck.index.base_line(file) + 1;
                outline.push(Symbol {
                    name: format!("lib {section}"),
                    detail: String::new(),
                    kind: SymbolKind::Section,
                    file,
                    range: Span::new(0, deck.files[file].text.len(), line),
                    selection: Span::new(0, 0, line),
                    children,
                });
            }
        }
    }
    outline
}

/// The end of the statement of `text` whose first line ends at byte
/// `line_end`: the end of its last `+` line. The blank lines and the
/// comment lines between `+` lines are passed over.
fn statement_end(text: &str, line_end: usize) -> usize {
    let mut end = line_end;
    // (the line break before the next line)
    let mut at = line_end;
    while at < text.len() {
        let start = at + 1;
        let stop = text[start..].find('\n').map_or(text.len(), |n| start + n);
        let line = text[start..stop].trim_start();
        if line.starts_with('+') {
            end = stop;
        } else if !(line.is_empty() || line.starts_with(['*', '$'])) {
            break;
        }
        at = stop;
    }
    end
}

/// An entry named by `name`, whose text is the line of the name: for a
/// model, an `X` line and a device, with the `+` lines of the statement
/// (a parameter is one of several of its statement).
fn symbol(deck: &Deck, file: usize, name: &Span, kind: SymbolKind, detail: String) -> Symbol {
    let text = &deck.files[file].text;
    let (start, mut end) = deck.lines(file).line_span(text, name.start);
    if matches!(
        kind,
        SymbolKind::Model | SymbolKind::Instance | SymbolKind::Device
    ) {
        end = statement_end(text, end);
    }
    Symbol {
        name: deck.text(file, name).to_owned(),
        detail,
        kind,
        file,
        range: Span::new(
            start.min(name.start),
            end.max(name.end()),
            name.line_num.get(),
        ),
        selection: *name,
        children: Vec::new(),
    }
}

/// The entries of the statements of `ast` (a file or a subckt body of file
/// `file`): its subckts, then the rest in the order of the lists of the
/// parse; the files it includes have their own outline. `budget` is the
/// number of entries that are not subckts that the outline can still take.
fn level_symbols(deck: &Deck, file: usize, ast: &ASTBuilder, budget: &mut usize) -> Vec<Symbol> {
    let mut subckts = Vec::new();
    let mut others = Vec::new();
    let mut dropped: Option<(usize, Span)> = None;
    let mut add = |name: &Span, kind: SymbolKind, detail: String, budget: &mut usize| {
        if *budget == 0 {
            dropped = Some((dropped.map_or(1, |d| d.0 + 1), *name));
        } else {
            *budget -= 1;
            others.push(symbol(deck, file, name, kind, detail));
        }
    };
    for segment in &ast.segments {
        let Segment::Local(local) = segment else {
            continue;
        };
        for subckt in &local.subckt {
            let ports: Vec<&str> = subckt.ports.iter().map(|p| deck.text(file, p)).collect();
            let mut entry = symbol(
                deck,
                file,
                &subckt.name,
                SymbolKind::Subckt,
                ports.join(" "),
            );
            entry.range = subckt.text;
            entry.children = level_symbols(deck, file, &subckt.ast, budget);
            subckts.push(entry);
        }
        for model in &local.model {
            add(&model.name, SymbolKind::Model, "model".to_owned(), budget);
        }
        for param in &local.param {
            add(&param.k, SymbolKind::Param, "param".to_owned(), budget);
        }
        for func in &local.param_func {
            add(&func.name, SymbolKind::Func, "function".to_owned(), budget);
        }
        for instance in &local.instance {
            let (kind, detail) = instance_detail(deck, file, instance);
            add(&instance.name, kind, detail, budget);
        }
    }
    if let Some((count, last)) = dropped {
        let mut more = symbol(deck, file, &last, SymbolKind::Device, String::new());
        more.name = format!("… {count} more");
        others.push(more);
    }
    subckts.extend(others);
    subckts
}

/// The kind of the entry of `instance`, and what the outline says of it:
/// the subckt of an `X` line, the model of a device.
fn instance_detail(deck: &Deck, file: usize, instance: &InstanceBuilder) -> (SymbolKind, String) {
    let text = |span: &Span| deck.text(file, span).to_owned();
    let device = SymbolKind::Device;
    match &instance.ctx {
        InstanceCtxBuilder::Subckt(x) => (SymbolKind::Instance, text(&x.cktname)),
        InstanceCtxBuilder::MOSFET(m) => (device, text(&m.mname)),
        InstanceCtxBuilder::BJT(q) => (device, text(&q.mname)),
        InstanceCtxBuilder::Diode(d) => (device, text(&d.mname)),
        InstanceCtxBuilder::Resistor(r)
        | InstanceCtxBuilder::Capacitor(r)
        | InstanceCtxBuilder::Inductor(r) => {
            (device, r.model.as_ref().map(text).unwrap_or_default())
        }
        _ => (device, String::new()),
    }
}
