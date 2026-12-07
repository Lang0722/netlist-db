//! The diagnostics of a deck: what the parser could not read in each of
//! its files, each with the text that it is about.
use crate::deck::Deck;
use netlist_db::{
    ParseError, ParseErrorInner, Parsed,
    parse_tree::{ASTBuilder, Segment},
};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Severity {
    Error,
    Warning,
}

/// One diagnostic: the bytes `start..end` of file `file` of its deck.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Diagnostic {
    pub file: usize,
    pub start: usize,
    pub end: usize,
    pub severity: Severity,
    pub message: String,
}

/// The most diagnostics of one file that a deck keeps; the count of the
/// rest is one more, at the start of the file.
pub const MAX_OF_A_FILE: usize = 5000;

/// The diagnostics of the files of `deck`, whose parse is `parsed`, in
/// the order of the files: the errors of the statements of each one
/// (also in its `.lib` sections), and its include lines whose file could
/// not be read.
pub fn diagnostics(deck: &Deck, parsed: &Parsed) -> Vec<Diagnostic> {
    let mut all = Vec::new();
    for (file, (_, ast)) in parsed.inner.iter().enumerate() {
        let mut found = Vec::new();
        collect(deck, file, ast, &mut found);
        let more = found.len().saturating_sub(MAX_OF_A_FILE);
        found.truncate(MAX_OF_A_FILE);
        if more > 0 {
            found.push(Diagnostic {
                file,
                start: 0,
                end: 0,
                severity: Severity::Warning,
                message: format!("{more} more problems of this file are not listed"),
            });
        }
        all.extend(found);
    }
    all
}

fn collect(deck: &Deck, file: usize, ast: &ASTBuilder, all: &mut Vec<Diagnostic>) {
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

fn diagnostic(deck: &Deck, file: usize, error: &ParseError) -> Diagnostic {
    let (start, end) = marked(deck, file, error);
    Diagnostic {
        file,
        start,
        end,
        severity: if error.is_warning() {
            Severity::Warning
        } else {
            Severity::Error
        },
        message: message(deck, file, &error.err),
    }
}

/// The word of `text` that starts at byte `from`, after its spaces: up to
/// the next white space. `None` when the line ends first.
fn word_from(text: &str, from: usize) -> Option<(usize, usize)> {
    let b = text.as_bytes();
    let start = (from..b.len()).find(|k| !matches!(b[*k], b' ' | b'\t'))?;
    let end = (start..b.len())
        .find(|k| b[*k].is_ascii_whitespace())
        .unwrap_or(b.len());
    (start < end && text.is_char_boundary(start)).then_some((start, end))
}

/// The text of file `file` that `error` is about, in this order: the
/// command of an unknown command; the word that the parser kept for the
/// error, or the word where its reading stopped (`ParseError::at`); the
/// name of a `.param` item with no value; else the first line of the
/// statement, from its place. An error with no place marks the start of
/// the text.
fn marked(deck: &Deck, file: usize, error: &ParseError) -> (usize, usize) {
    let text = &deck.files[file].text;
    if let ParseErrorInner::Unknown(command) = &error.err {
        // (with its `.`)
        return (command.start.saturating_sub(1), command.end());
    }
    let kept = error.at.and_then(|at| {
        if at.len > 0 {
            Some((at.start, at.end()))
        } else {
            word_from(text, at.start)
        }
    });
    if let Some(word) = kept.filter(|(_, end)| *end <= text.len()) {
        return word;
    }
    let Some(pos) = error.pos else {
        return (0, 0);
    };
    let start = pos.start.min(text.len());
    if let ParseErrorInner::ParamNoValue { .. } = error.err
        && let Some(word) = word_from(text, start)
    {
        return word;
    }
    let (_, line_end) = deck.lines(file).line_span(text, start);
    let end = start
        + text
            .get(start..line_end)
            .map_or(0, |line| line.trim_end().len());
    (start, end.max(start))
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
