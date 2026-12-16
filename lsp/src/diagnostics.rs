//! The diagnostics of a deck: what the parser could not read in each of
//! its files, each with the text that it is about. The engine makes them
//! (`cpp/src/editor/faults.h`): of one file it keeps a limited number,
//! and counts the rest in one more.
use crate::deck::Deck;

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

/// The diagnostics of the files of `deck`, in the order of the files:
/// the errors of the statements of each one (also in its `.lib`
/// sections), and its include lines whose file could not be read.
pub fn diagnostics(deck: &Deck) -> Vec<Diagnostic> {
    let faults = deck.document().faults();
    faults
        .map(|fault| Diagnostic {
            file: fault.file,
            start: fault.start,
            end: fault.end,
            severity: if fault.warning {
                Severity::Warning
            } else {
                Severity::Error
            },
            message: fault.message,
        })
        .collect()
}
