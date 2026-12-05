//! The diagnostics of a document: what the parser could not read in it,
//! each at its line.
use crate::{deck::Deck, symbols::range};
use netlist_db::{
    ParseError, ParseErrorInner, Span,
    parse_tree::{ASTBuilder, Segment},
};
use serde_json::{Value, json};
use std::path::Path;

// The severities of the protocol
const ERROR: u32 = 1;
const WARNING: u32 = 2;

/// The diagnostics of the document `path` of `deck`, as the `Diagnostic`
/// list of the protocol: the errors of its statements (also in its `.lib`
/// sections), and the include lines whose file could not be read.
pub fn diagnostics(deck: &Deck, path: &Path) -> Vec<Value> {
    let mut all = Vec::new();
    for file in deck.files_of(path) {
        collect(deck, file, &deck.parsed.inner[file].1, &mut all);
    }
    all
}

fn collect(deck: &Deck, file: usize, ast: &ASTBuilder, all: &mut Vec<Value>) {
    for segment in &ast.segments {
        match segment {
            Segment::Local(local) => {
                for error in &local.errors {
                    all.push(diagnostic(deck, file, error));
                }
                for subckt in &local.subckt {
                    collect(deck, file, &subckt.ast, all);
                }
            }
            Segment::Include { res, .. } => {
                if let Some(Err(error)) = res.get() {
                    all.push(diagnostic(deck, file, error));
                }
            }
            Segment::Cond { .. } | Segment::Alter { .. } => {}
        }
    }
}

/// The diagnostic of `error` of file `file`: from its place to the end of
/// the line, or line 1 for an error with no place.
fn diagnostic(deck: &Deck, file: usize, error: &ParseError) -> Value {
    let text = &deck.files[file].text;
    let span = match error.pos {
        Some(pos) => {
            let start = pos.start.min(text.len());
            let (_, end) = deck.lines(file).line_span(text, start);
            Span::new(start, end.max(start), pos.line_num)
        }
        None => Span::new(0, 0, 1),
    };
    json!({
        "range": range(deck, file, &span),
        "severity": if error.is_warning() { WARNING } else { ERROR },
        "source": "netlist",
        "message": message(deck, file, &error.err),
    })
}

/// The text of `error` for a reader
fn message(deck: &Deck, file: usize, error: &ParseErrorInner) -> String {
    match error {
        ParseErrorInner::Unknown(command) => format!(
            "unknown command `.{}`: it is kept as written",
            deck.text(file, command)
        ),
        other => other.to_string(),
    }
}
