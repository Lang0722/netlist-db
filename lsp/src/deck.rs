//! A deck as the server holds it: a document and the files it includes,
//! each with its URI, and the places in them (the engine's places of the
//! files as written, with the columns of the editor).
use crate::{
    lines::{Position, byte_column, utf16_column},
    uri::{self, canonical, normal},
};
use netlist_query::{
    SupplyText,
    editor::{Document, Fault, TextPlace},
    language,
};
use std::{
    collections::HashMap,
    path::{Path, PathBuf},
    sync::Arc,
};

/// The texts of the documents that are open in the editor, by canonical
/// path: the parser reads these and not the files. A snapshot: a change in
/// the editor makes a new one.
pub type Buffers = Arc<HashMap<PathBuf, Arc<str>>>;

/// The URIs of the documents that are open in the editor, as it names
/// them, by canonical path
pub type Uris = HashMap<PathBuf, String>;

/// `buffers` as the texts that the parser reads in place of the files
pub fn supply(buffers: &Buffers) -> SupplyText {
    let buffers = buffers.clone();
    SupplyText(Arc::new(move |path: &Path| {
        buffers.get(&canonical(path)).map(|text| Ok(text.clone()))
    }))
}

/// One text of a deck: a whole file, or a `.lib` section of one.
#[derive(Debug)]
pub struct DeckFile {
    /// The canonical path, by which files are compared
    pub path: PathBuf,
    /// The URI of the file for the editor: that of its open document,
    /// else the path as the deck reads it (under the folder of the
    /// document, links not followed)
    pub uri: String,
}

/// A document (the root) with the files it includes, as the answers need
/// them. The engine parses it ([`Document`]), keeps the texts and its
/// tables, and answers what its names name.
#[derive(Debug)]
pub struct Deck {
    pub root: PathBuf,
    /// In the order of the deck, as the engine numbers them
    pub files: Vec<DeckFile>,
    /// The parse of the engine
    document: Arc<Document>,
    /// The count of the changes of the texts when the parse read them
    /// (see the server): a deck is that of the texts up to this change
    pub revision: u64,
}

/// A place in a deck: a file of it and a byte offset in its text.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Place {
    pub file: usize,
    pub offset: usize,
}

impl Deck {
    /// Parses the document `root` (a canonical path) and the files it
    /// includes; the texts of `buffers` stand for their files. The `.lib`
    /// sections that the document defines are parsed too, so that a
    /// library file shows what its sections hold.
    /// `uris` names the open documents: the deck is read under the name
    /// that the editor has for `root`, so the files it includes are named
    /// under the same folder.
    pub fn load(root: &Path, buffers: &Buffers, uris: &Uris, revision: u64) -> Deck {
        let named = uris
            .get(root)
            .and_then(|uri| uri::to_path(uri))
            .unwrap_or_else(|| root.to_path_buf());
        let document = Arc::new(Document::load(&named, Some(&supply(buffers))));
        let files: Vec<DeckFile> = (0..document.files())
            .map(|file| {
                let read = document.file(file);
                let path = canonical(&read.path());
                let uri = match uris.get(&path) {
                    Some(uri) => uri.clone(),
                    None => uri::from_path(&normal(&read.path())),
                };
                DeckFile { path, uri }
            })
            .collect();
        Deck {
            root: root.to_path_buf(),
            files,
            document,
            revision,
        }
    }

    /// The parse of the engine: its outline, its diagnostics, and the
    /// answers about its names
    pub fn document(&self) -> &Arc<Document> {
        &self.document
    }

    /// `place` as the engine names it
    pub fn language_place(&self, place: Place) -> language::Place<'_> {
        language::Place {
            document: &self.document,
            file: place.file,
            offset: place.offset,
        }
    }

    /// The place as written of the editor position `position` of the
    /// document `path`
    pub fn text_place(&self, path: &Path, position: Position) -> TextPlace {
        let line = self
            .files_of(path)
            .find_map(|file| self.document.line(file, position.line));
        TextPlace {
            line: position.line,
            column: line.map_or(position.character as usize, |line| {
                byte_column(line, position.character)
            }),
        }
    }

    /// The editor position of `place`
    pub fn position(&self, place: Place) -> Position {
        self.editor_position(place.file, self.document.place(place.file, place.offset))
    }

    /// The editor position of the place as written `place` of file `file`
    pub fn editor_position(&self, file: usize, place: TextPlace) -> Position {
        let line = self.document.line(file, place.line).unwrap_or_default();
        Position {
            line: place.line,
            character: utf16_column(line, place.column),
        }
    }

    /// The files of the deck that are the whole file or a section of the
    /// document `path`
    pub fn files_of<'a>(&'a self, path: &'a Path) -> impl Iterator<Item = usize> + 'a {
        (0..self.files.len()).filter(move |f| self.files[*f].path == path)
    }
}

/// What a parse leaves: the deck, and the faults of its files in the
/// order of the files. The engine keeps its tables and not its parse tree,
/// which is the largest part of a parse (5 to 16 times the text).
pub struct Parse {
    pub deck: Deck,
    pub faults: Vec<Fault>,
}

/// Parses the document `root` and the files it includes ([`Deck::load`]).
pub fn parse(root: &Path, buffers: &Buffers, uris: &Uris, revision: u64) -> Parse {
    let deck = Deck::load(root, buffers, uris, revision);
    let faults = deck.document().faults().collect();
    Parse { deck, faults }
}
