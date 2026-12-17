//! The parse of a document: what the server keeps of it. The engine
//! parses, and keeps its tables and not its parse tree, which is the
//! largest part of a parse (5 to 16 times the text).
use crate::{
    deck::{Buffers, Deck, Uris},
    diagnostics::{Diagnostic, diagnostics},
};
use std::path::Path;

/// What a parse leaves
pub struct Parse {
    /// The deck, with the outline of the document
    pub deck: Deck,
    /// The diagnostics of the files of the deck, in the order of the files
    pub faults: Vec<Diagnostic>,
}

/// Parses the document `root` and the files it includes ([`Deck::load`]).
pub fn parse(root: &Path, buffers: &Buffers, uris: &Uris, revision: u64) -> Parse {
    let deck = Deck::load(root, buffers, uris, revision);
    let faults = diagnostics(&deck);
    Parse { deck, faults }
}
