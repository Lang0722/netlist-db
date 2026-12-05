//! The outline of a document: its subckts with what they hold, its
//! models, parameters and elements, and its `.lib` sections.
use crate::deck::{Deck, Place};
use netlist_db::{
    Span,
    instance::{InstanceBuilder, InstanceCtxBuilder},
    parse_tree::{ASTBuilder, Segment},
};
use serde_json::{Value, json};
use std::path::Path;

/// The most entries of an outline that are not subckts (a deck of a
/// million devices would give an outline that no editor shows). Every
/// subckt is listed; where the entries end, each level counts the rest in
/// one last entry.
const MAX_ELEMENTS: usize = 20_000;

// The symbol kinds of the protocol that the outline uses
const MODULE: u32 = 2;
const NAMESPACE: u32 = 3;
const FIELD: u32 = 8;
const FUNCTION: u32 = 12;
const CONSTANT: u32 = 14;
const OBJECT: u32 = 19;
const STRUCT: u32 = 23;

/// The outline of the document `path` of `deck`, as the `DocumentSymbol`
/// list of the protocol.
pub fn document_symbols(deck: &Deck, path: &Path) -> Vec<Value> {
    let mut outline = Vec::new();
    let mut budget = MAX_ELEMENTS;
    for file in deck.files_of(path) {
        let ast = &deck.parsed.inner[file].1;
        let symbols = level_symbols(deck, file, ast, &mut budget);
        match &deck.files[file].section {
            None => outline.extend(symbols),
            Some(section) => {
                if symbols.is_empty() {
                    continue;
                }
                let text = &deck.files[file].text;
                let whole = Span::new(0, text.len(), 1);
                let range = range(deck, file, &whole);
                outline.push(json!({
                    "name": format!("lib {section}"),
                    "kind": NAMESPACE,
                    "range": range,
                    "selectionRange": {"start": range["start"], "end": range["start"]},
                    "children": symbols,
                }));
            }
        }
    }
    outline
}

/// The range of `span` of file `file`, as the protocol writes it
pub fn range(deck: &Deck, file: usize, span: &Span) -> Value {
    let at = |offset| {
        let p = deck.position(Place { file, offset });
        json!({"line": p.line, "character": p.character})
    };
    json!({"start": at(span.start), "end": at(span.end())})
}

/// A symbol named by `name`, whose range is the line of the name
fn symbol(deck: &Deck, file: usize, name: &Span, kind: u32, detail: &str) -> Value {
    let text = &deck.files[file].text;
    let (start, end) = deck.lines(file).line_span(text, name.start);
    let line = Span::new(start.min(name.start), end.max(name.end()), 1);
    json!({
        "name": deck.text(file, name),
        "detail": detail,
        "kind": kind,
        "range": range(deck, file, &line),
        "selectionRange": range(deck, file, name),
    })
}

/// The symbols of the statements of `ast` (a file or a subckt body of file
/// `file`), in the order of the lists of the parse; the files it includes
/// have their own outline. `budget` is the number of entries that are not
/// subckts that the outline can still take.
fn level_symbols(deck: &Deck, file: usize, ast: &ASTBuilder, budget: &mut usize) -> Vec<Value> {
    let mut symbols = Vec::new();
    let mut dropped = 0_usize;
    let mut last = None;
    let mut add = |name: &Span, kind: u32, detail: &str, budget: &mut usize| {
        if *budget == 0 {
            dropped += 1;
            last = Some(*name);
        } else {
            *budget -= 1;
            symbols.push(symbol(deck, file, name, kind, detail));
        }
    };
    let mut subckts = Vec::new();
    for segment in &ast.segments {
        let Segment::Local(local) = segment else {
            continue;
        };
        for subckt in &local.subckt {
            let ports: Vec<&str> = subckt.ports.iter().map(|p| deck.text(file, p)).collect();
            let mut s = symbol(deck, file, &subckt.name, MODULE, &ports.join(" "));
            s["range"] = range(deck, file, &subckt.text);
            s["children"] = Value::Array(level_symbols(deck, file, &subckt.ast, budget));
            subckts.push(s);
        }
        for model in &local.model {
            add(&model.name, STRUCT, "model", budget);
        }
        for param in &local.param {
            add(&param.k, CONSTANT, "param", budget);
        }
        for func in &local.param_func {
            add(&func.name, FUNCTION, "function", budget);
        }
        for instance in &local.instance {
            let (kind, detail) = instance_detail(deck, file, instance);
            add(&instance.name, kind, &detail, budget);
        }
    }
    if let Some(last) = last {
        let mut more = symbol(deck, file, &last, FIELD, "");
        more["name"] = json!(format!("… {dropped} more"));
        symbols.push(more);
    }
    subckts.extend(symbols);
    subckts
}

/// The kind of the symbol of `instance`, and what the outline says of it:
/// the subckt of an `X` line, the model of a device.
fn instance_detail(deck: &Deck, file: usize, instance: &InstanceBuilder) -> (u32, String) {
    let text = |span: &Span| deck.text(file, span).to_owned();
    match &instance.ctx {
        InstanceCtxBuilder::Subckt(x) => (OBJECT, text(&x.cktname)),
        InstanceCtxBuilder::MOSFET(m) => (FIELD, text(&m.mname)),
        InstanceCtxBuilder::BJT(q) => (FIELD, text(&q.mname)),
        InstanceCtxBuilder::Diode(d) => (FIELD, text(&d.mname)),
        InstanceCtxBuilder::Resistor(r)
        | InstanceCtxBuilder::Capacitor(r)
        | InstanceCtxBuilder::Inductor(r) => {
            (FIELD, r.model.as_ref().map(text).unwrap_or_default())
        }
        _ => (FIELD, String::new()),
    }
}
