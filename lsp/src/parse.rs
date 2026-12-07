//! The parse of a document: what the server keeps of it. The parse tree of
//! `netlist-db` is the largest part of a parse (5 to 16 times the text),
//! and no answer reads it once the deck, the outline and the diagnostics
//! are made from it: it is dropped here, on the thread of the parse.
use crate::{
    deck::{Buffers, Deck, Uris},
    diagnostics::{Diagnostic, diagnostics},
    symbols::{Symbol, document_symbols},
};
use std::path::Path;

/// What a parse leaves
pub struct Parse {
    pub deck: Deck,
    /// The outline of the document
    pub outline: Vec<Symbol>,
    /// The diagnostics of the files of the deck, in the order of the files
    pub faults: Vec<Diagnostic>,
}

/// Parses the document `root` and the files it includes ([`Deck::load`]).
pub fn parse(
    runtime: &tokio::runtime::Runtime,
    root: &Path,
    buffers: &Buffers,
    uris: &Uris,
    revision: u64,
) -> Parse {
    let (deck, tree) = Deck::load(runtime, root, buffers, uris, revision);
    let outline = document_symbols(&deck, &tree, root);
    let faults = diagnostics(&deck, &tree);
    Parse {
        deck,
        outline,
        faults,
    }
}
