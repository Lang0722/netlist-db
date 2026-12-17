//! The answers as the protocol writes them: the one place that knows the
//! JSON of a range, a location, a diagnostic, a symbol, a fold or an
//! entry of the call tree. The engine gives the answers about names as
//! texts of the files of a deck (`{"file", "start", "end"}`); the other
//! modules give plain values.
use crate::{
    deck::{Deck, Place},
    lines::Position,
};
use netlist_query::editor::{Fault, Fold, NONE, TextRange, symbol_kind};
use serde_json::{Value, json};
use std::{collections::HashMap, fmt::Write};

/// The `Location`s of the bytes `start..end` of file `file` of each deck,
/// as JSON text (as JSON values, a million of them take gigabytes)
pub fn locations<'a>(texts: impl Iterator<Item = (&'a Deck, usize, usize, usize)>) -> String {
    let mut uris: HashMap<(*const Deck, usize), String> = HashMap::new();
    let mut out = String::from("[");
    for (deck, file, start, end) in texts {
        if out.len() > 1 {
            out.push(',');
        }
        let uri = uris
            .entry((deck, file))
            .or_insert_with(|| Value::from(deck.files[file].uri.as_str()).to_string());
        let at = |offset| deck.position(Place { file, offset });
        out.push_str(r#"{"uri":"#);
        out.push_str(uri);
        out.push_str(r#","range":{"start":"#);
        write_position(&mut out, at(start));
        out.push_str(r#","end":"#);
        write_position(&mut out, at(end));
        out.push_str("}}");
    }
    out.push(']');
    out
}

/// Writes the JSON of `p` to `out`.
fn write_position(out: &mut String, p: Position) {
    let _ = write!(out, r#"{{"line":{},"character":{}}}"#, p.line, p.character);
}

/// The position of byte `offset` of file `file`
pub fn position(deck: &Deck, file: usize, offset: usize) -> Value {
    let p = deck.position(Place { file, offset });
    json!({"line": p.line, "character": p.character})
}

/// The range of the bytes `start..end` of file `file`
pub fn range(deck: &Deck, file: usize, start: usize, end: usize) -> Value {
    json!({"start": position(deck, file, start), "end": position(deck, file, end)})
}

/// The number `key` of the answer `value` of the engine
fn number(value: &Value, key: &str) -> usize {
    value[key].as_u64().unwrap_or_default() as usize
}

/// The range of the text `text` of an answer of the engine, in file `file`
fn range_of(deck: &Deck, file: usize, text: &Value) -> Value {
    range(deck, file, number(text, "start"), number(text, "end"))
}

/// The `Location` of the text `text` of an answer of the engine
pub fn location(deck: &Deck, text: &Value) -> Value {
    let file = number(text, "file");
    json!({"uri": deck.files[file].uri, "range": range_of(deck, file, text)})
}

/// The `Diagnostic` of `fault`, a fault of the parse of `deck`
pub fn diagnostic(deck: &Deck, fault: &Fault) -> Value {
    json!({
        "range": range(deck, fault.file, fault.start, fault.end),
        // 2: Warning, 1: Error
        "severity": if fault.warning { 2 } else { 1 },
        "source": "netlist",
        "message": fault.message,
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

/// The `CallHierarchyItem` of `item`, an entry of an answer of the
/// engine. Its `data` says which deck it is of (the URI of the document
/// of the deck) and what it stands for, so that a later request about the
/// item finds its cell again.
pub fn call_item(deck: &Deck, item: &Value) -> Value {
    let file = number(item, "file");
    let stands = item["stands"].as_str().unwrap_or("none");
    let kind = match stands {
        "top" => 1,   // File
        "line" => 19, // Object
        _ => 2,       // Module
    };
    let root = deck.files.iter().find(|file| file.path == deck.root);
    json!({
        "name": item["name"],
        "detail": item["detail"],
        "kind": kind,
        "uri": deck.files[file].uri,
        "range": range_of(deck, file, &item["range"]),
        "selectionRange": range_of(deck, file, &item["selection"]),
        "data": {"root": root.map(|file| file.uri.as_str()), "cell": stands},
    })
}

/// A `CallHierarchyIncomingCall` (`from`) or a `CallHierarchyOutgoingCall`
/// (`to`) of `call`, a call of an answer of the engine: `holder` is the
/// file of the entry that holds the `X` lines.
pub fn call(deck: &Deck, call: &Value, end: &str, holder: usize) -> Value {
    let lines: Vec<Value> = call["lines"]
        .as_array()
        .into_iter()
        .flatten()
        .map(|line| range_of(deck, holder, line))
        .collect();
    json!({end: call_item(deck, &call["item"]), "fromRanges": lines})
}

/// The `DocumentHighlight` of `mark`, a mark of an answer of the engine:
/// where the name is defined, the editor marks it as written, else as a
/// use.
pub fn highlight(deck: &Deck, mark: &Value) -> Value {
    json!({
        "range": range_of(deck, number(mark, "file"), mark),
        // 3: Write, 2: Read
        "kind": if mark["defined"] == true { 3 } else { 2 },
    })
}

/// The `TypeHierarchyItem` that stands for a net: its name, what `detail`
/// says of it, and the text `at` of an answer of the engine that names it.
/// `is_net`: the entry is a net (not the count of the entries left out);
/// its `data` says which deck it is of.
pub fn net_item(deck: &Deck, name: &str, detail: &str, at: &Value, is_net: bool) -> Value {
    let file = number(at, "file");
    let range = range_of(deck, file, at);
    let root = deck.files.iter().find(|file| file.path == deck.root);
    json!({
        "name": name,
        "detail": detail,
        // 13: Variable
        "kind": 13,
        "uri": deck.files[file].uri,
        "range": range,
        "selectionRange": range,
        "data": {"root": root.map(|file| file.uri.as_str()), "net": is_net},
    })
}

/// A hover with the Markdown text `text`
pub fn hover(text: &str) -> Value {
    json!({"contents": {"kind": "markdown", "value": text}})
}

/// The `InlayHint` of `hint`, a hint of an answer of the engine: a value
/// after its text, a port name before its node (as the name of a
/// parameter before an argument).
pub fn inlay_hint(deck: &Deck, hint: &Value) -> Value {
    let position = position(deck, number(hint, "file"), number(hint, "offset"));
    let label = &hint["label"];
    match hint["kind"].as_str() {
        Some("pin") => json!({
            "position": position,
            "label": label,
            // 2: Parameter
            "kind": 2,
            "paddingRight": true,
        }),
        _ => json!({
            "position": position,
            "label": label,
            "paddingLeft": true,
        }),
    }
}
