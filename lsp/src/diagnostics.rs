//! The diagnostics of a deck: what the parser could not read in a
//! document, each with the text that it is about, and what the loader of
//! `netlist-query` found in the deck once it is evaluated (an `X` line
//! whose subckt nothing defines, a parameter with no definition), each at
//! the line of its statement.
use crate::{
    deck::{Deck, Place},
    lines::Position,
    uri,
};
use netlist_db::{
    ParseError, ParseErrorInner,
    parse_tree::{ASTBuilder, Segment},
};
use netlist_query::{Level, MAX_LIMIT, Netlist, Page};
use std::{
    collections::HashSet,
    path::{Path, PathBuf},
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
    /// The name of the kind of problem, for one that the loader found
    /// (`unresolved_subckt`)
    pub code: Option<&'static str>,
    pub message: String,
}

/// The diagnostics of the document `path` of `deck`: the errors of its
/// statements (also in its `.lib` sections), and the include lines whose
/// file could not be read.
pub fn diagnostics(deck: &Deck, path: &Path) -> Vec<Diagnostic> {
    let mut errors = Vec::new();
    for file in deck.files_of(path) {
        collect(file, &deck.parsed.inner[file].1, &mut errors);
    }
    errors
        .into_iter()
        .map(|(file, error)| diagnostic(deck, file, error))
        .collect()
}

/// The errors of the statements of `ast`, of file `file`, and of its
/// include lines, each with its file
fn collect<'a>(file: usize, ast: &'a ASTBuilder, all: &mut Vec<(usize, &'a ParseError)>) {
    for segment in &ast.segments {
        match segment {
            Segment::Local(local) => {
                all.extend(local.errors.iter().map(|error| (file, error)));
                for subckt in &local.subckt {
                    collect(file, &subckt.ast, all);
                }
            }
            Segment::Include { res, .. } => {
                if let Some(Err(error)) = res.get() {
                    all.push((file, error));
                }
            }
            Segment::Cond { .. } | Segment::Alter { .. } => {}
        }
    }
}

/// The most diagnostics of each level that an evaluation shows
const MAX_LOADED: usize = MAX_LIMIT;

/// The diagnostics of the evaluation `net` of `deck`: the errors and the
/// warnings of the loader, each at the first line of its statement (the
/// loader gives a line, not a word). The loader also reports what the
/// parser could not read: those are left out, the parse of the deck gives
/// them with their word ([`diagnostics`]). One with no place, or with a
/// place that the deck does not hold, is at the start of the document of
/// the deck.
pub fn loaded_diagnostics(deck: &Deck, net: &Netlist) -> Vec<Diagnostic> {
    // the lines of the statements with a parser error, by document
    let mut parsed: HashSet<(&Path, u32)> = HashSet::new();
    for file in 0..deck.files.len() {
        let mut errors = Vec::new();
        collect(file, &deck.parsed.inner[file].1, &mut errors);
        for (file, error) in errors {
            if let Some(pos) = error.pos {
                let offset = pos.start.min(deck.files[file].text.len());
                let line = deck.position(Place { file, offset }).line;
                parsed.insert((&deck.files[file].path, line));
            }
        }
    }
    let root = deck.files_of(&deck.root).next().unwrap_or(0);
    let mut all = Vec::new();
    for (level, severity) in [
        (Level::Error, Severity::Error),
        (Level::Warning, Severity::Warning),
    ] {
        let page = Page {
            limit: MAX_LOADED,
            cursor: None,
        };
        let Ok(found) = net.diagnostics(Some(level), &page) else {
            continue;
        };
        for found in found.items {
            let at = found.loc.as_ref().map(|loc| {
                let path: PathBuf = uri::canonical(Path::new(&loc.file));
                (path, loc.line.saturating_sub(1))
            });
            if let Some((path, line)) = &at
                && parsed.contains(&(path.as_path(), *line))
            {
                continue;
            }
            let place = at.as_ref().and_then(|(path, line)| {
                let position = Position {
                    line: *line,
                    character: 0,
                };
                deck.locate(path, position)
            });
            let (file, start, end, message) = match (place, &found.loc) {
                (Some(place), _) => {
                    let text = &deck.files[place.file].text;
                    let (start, end) = deck.lines(place.file).line_span(text, place.offset);
                    let line = &text[start..end];
                    let end = start + line.trim_end().len();
                    let start = end - line.trim().len();
                    (place.file, start, end, found.message)
                }
                (None, Some(loc)) => {
                    let message = format!("{}:{}: {}", loc.file, loc.line, found.message);
                    (root, 0, 0, message)
                }
                (None, None) => (root, 0, 0, found.message),
            };
            all.push(Diagnostic {
                file,
                start,
                end,
                severity,
                code: Some(found.code),
                message,
            });
        }
    }
    all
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
        code: None,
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
