//! The answers as the protocol writes them: the one place that knows the
//! JSON of a range, a location, a diagnostic, a symbol or a fold. The
//! modules that find the answers give plain values.
use crate::{
    deck::{Deck, Place},
    diagnostics::{Diagnostic, Severity},
    fold::{Fold, FoldKind},
    inlay::Hint,
    resolve::Found,
    symbols::{Symbol, SymbolKind},
};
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
    let mut diagnostic = json!({
        "range": range(deck, d.file, d.start, d.end),
        "severity": match d.severity {
            Severity::Error => 1,
            Severity::Warning => 2,
        },
        "source": "netlist",
        "message": d.message,
    });
    if let Some(code) = d.code {
        diagnostic["code"] = json!(code);
    }
    diagnostic
}

/// The `DocumentSymbol` of `symbol`, with its children
pub fn symbol(deck: &Deck, symbol: &Symbol) -> Value {
    // the symbol kinds of the protocol
    let kind = match symbol.kind {
        SymbolKind::Subckt => 2,    // Module
        SymbolKind::Section => 3,   // Namespace
        SymbolKind::Device => 8,    // Field
        SymbolKind::Func => 12,     // Function
        SymbolKind::Param => 14,    // Constant
        SymbolKind::Instance => 19, // Object
        SymbolKind::Model => 23,    // Struct
    };
    let span = |span: &netlist_db::Span| range(deck, symbol.file, span.start, span.end());
    let children: Vec<Value> = symbol
        .children
        .iter()
        .map(|c| self::symbol(deck, c))
        .collect();
    json!({
        "name": symbol.name,
        "detail": symbol.detail,
        "kind": kind,
        "range": span(&symbol.range),
        "selectionRange": span(&symbol.selection),
        "children": children,
    })
}

pub fn fold(fold: &Fold) -> Value {
    let mut range = json!({"startLine": fold.start, "endLine": fold.end});
    if fold.kind == FoldKind::Comment {
        range["kind"] = json!("comment");
    }
    range
}

/// A hover with the Markdown text `text`
pub fn hover(text: &str) -> Value {
    json!({"contents": {"kind": "markdown", "value": text}})
}

/// The `InlayHint` of `hint`
pub fn inlay_hint(deck: &Deck, hint: &Hint) -> Value {
    json!({
        "position": position(deck, hint.file, hint.offset),
        "label": hint.label,
        "paddingLeft": true,
    })
}
