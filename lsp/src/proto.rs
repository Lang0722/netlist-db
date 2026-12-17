//! The answers as the protocol writes them: the one place that knows the
//! JSON of a range, a location, a diagnostic, a symbol, a fold or an
//! entry of the call tree. The
//! modules that find the answers give plain values.
use crate::{
    calls::{Call, Cell, Item, Stands},
    deck::{Deck, Place},
    diagnostics::{Diagnostic, Severity},
    inlay::{Hint, HintKind},
    resolve::Found,
};
use netlist_query::editor::{Fold, NONE, TextRange, symbol_kind};
use serde_json::{Value, json};

/// The position of byte `offset` of file `file`
pub fn position(deck: &Deck, file: usize, offset: usize) -> Value {
    let p = deck.position(Place { file, offset });
    json!({"line": p.line, "character": p.character})
}

/// The range of the bytes `start..end` of file `file`
pub fn range(deck: &Deck, file: usize, start: usize, end: usize) -> Value {
    json!({"start": position(deck, file, start), "end": position(deck, file, end)})
}

/// The `Location` of `found`
pub fn location(deck: &Deck, found: &Found) -> Value {
    json!({
        "uri": deck.files[found.file].uri,
        "range": range(deck, found.file, found.span.start, found.span.end()),
    })
}

pub fn diagnostic(deck: &Deck, d: &Diagnostic) -> Value {
    json!({
        "range": range(deck, d.file, d.start, d.end),
        "severity": match d.severity {
            Severity::Error => 1,
            Severity::Warning => 2,
        },
        "source": "netlist",
        "message": d.message,
    })
}

/// The outline of `deck`, the engine's, as `DocumentSymbol`s: each entry
/// with the entries inside it as its children
pub fn outline(deck: &Deck) -> Value {
    let range = |file: usize, range: &TextRange| {
        let start = deck.editor_position(file, range.start);
        let end = deck.editor_position(file, range.end);
        json!({
            "start": {"line": start.line, "character": start.character},
            "end": {"line": end.line, "character": end.character},
        })
    };
    let entries: Vec<_> = deck.document().symbols().collect();
    let mut symbols: Vec<Value> = entries
        .iter()
        .map(|entry| {
            // the symbol kinds of the protocol
            let kind = match entry.kind {
                symbol_kind::SUBCKT => 2,    // Module
                symbol_kind::SECTION => 3,   // Namespace
                symbol_kind::FUNC => 12,     // Function
                symbol_kind::PARAM => 14,    // Constant
                symbol_kind::INSTANCE => 19, // Object
                symbol_kind::MODEL => 23,    // Struct
                _ => 8,                      // Field: a device, or those left out
            };
            let file = entry.file as usize;
            json!({
                "name": entry.name,
                "detail": entry.detail,
                "kind": kind,
                "range": range(file, &entry.range),
                "selectionRange": range(file, &entry.selection),
                "children": [],
            })
        })
        .collect();
    // (an entry comes before those inside it: from the last one, each goes
    // into the one that holds it)
    let mut outline = Vec::new();
    for (at, entry) in entries.iter().enumerate().rev() {
        let symbol = std::mem::take(&mut symbols[at]);
        match entry.parent {
            NONE => outline.push(symbol),
            parent => {
                let children = &mut symbols[parent as usize]["children"];
                children.as_array_mut().expect("children").insert(0, symbol);
            }
        }
    }
    outline.reverse();
    Value::Array(outline)
}

pub fn fold(fold: &Fold) -> Value {
    let mut range = json!({"startLine": fold.start, "endLine": fold.end});
    if fold.comment {
        range["kind"] = json!("comment");
    }
    range
}

/// The `CallHierarchyItem` of `item`. Its `data` says which deck it is
/// of (the URI of the document of the deck) and what it stands for, so
/// that a later request about the item finds its cell again.
pub fn call_item(deck: &Deck, item: &Item) -> Value {
    let span = |span: &netlist_query::editor::Span| range(deck, item.file, span.start, span.end());
    let (kind, cell) = match item.stands {
        Stands::Cell(Cell::TopLevel { .. }) => (1, "top"), // File
        Stands::Cell(Cell::Subckt { .. }) => (2, "subckt"), // Module
        Stands::Line => (19, "line"),                      // Object
        Stands::Nothing => (2, "none"),
    };
    let root = deck.files.iter().find(|file| file.path == deck.root);
    json!({
        "name": item.name,
        "detail": item.detail,
        "kind": kind,
        "uri": deck.files[item.file].uri,
        "range": span(&item.range),
        "selectionRange": span(&item.selection),
        "data": {"root": root.map(|file| file.uri.as_str()), "cell": cell},
    })
}

/// A `CallHierarchyIncomingCall` (`from`) or a `CallHierarchyOutgoingCall`
/// (`to`) of `call`: `holder` is the file of the entry that holds the `X`
/// lines.
pub fn call(deck: &Deck, call: &Call, end: &str, holder: usize) -> Value {
    let lines: Vec<Value> = call
        .lines
        .iter()
        .map(|line| range(deck, holder, line.start, line.end()))
        .collect();
    json!({end: call_item(deck, &call.item), "fromRanges": lines})
}

/// The `DocumentHighlight` of `found`: `defined` where the name is
/// defined (the editor marks it as written), else a use.
pub fn highlight(deck: &Deck, found: &Found, defined: bool) -> Value {
    json!({
        "range": range(deck, found.file, found.span.start, found.span.end()),
        // 3: Write, 2: Read
        "kind": if defined { 3 } else { 2 },
    })
}

/// The `TypeHierarchyItem` that stands for a net: its name, what `detail`
/// says of it, and the word `at` that names it. `is_net`: the entry is a
/// net (not the count of the entries left out); its `data` says which
/// deck it is of.
pub fn net_item(deck: &Deck, name: &str, detail: &str, at: &Found, is_net: bool) -> Value {
    let range = range(deck, at.file, at.span.start, at.span.end());
    let root = deck.files.iter().find(|file| file.path == deck.root);
    json!({
        "name": name,
        "detail": detail,
        // 13: Variable
        "kind": 13,
        "uri": deck.files[at.file].uri,
        "range": range,
        "selectionRange": range,
        "data": {"root": root.map(|file| file.uri.as_str()), "net": is_net},
    })
}

/// A hover with the Markdown text `text`
pub fn hover(text: &str) -> Value {
    json!({"contents": {"kind": "markdown", "value": text}})
}

/// The `InlayHint` of `hint`: a value after its text, a port name before
/// its node (as the name of a parameter before an argument).
pub fn inlay_hint(deck: &Deck, hint: &Hint) -> Value {
    let position = position(deck, hint.file, hint.offset);
    match hint.kind {
        HintKind::Value => json!({
            "position": position,
            "label": hint.label,
            "paddingLeft": true,
        }),
        HintKind::PinName => json!({
            "position": position,
            "label": hint.label,
            // 2: Parameter
            "kind": 2,
            "paddingRight": true,
        }),
    }
}
