//! A deck as the server holds it: a document and the files it includes,
//! their texts, the index of their names, and the places in them.
use crate::{
    index::Index,
    joins::Joins,
    lines::{LineIndex, Position},
    uri::{self, canonical, normal},
};
use netlist_query::{
    SupplyText, decode_text,
    editor::{Document, Span, canonical_command},
};
use std::{
    collections::HashMap,
    ops::Deref,
    path::{Path, PathBuf},
    sync::{Arc, OnceLock},
    time::{Duration, Instant},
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
        buffers
            .get(&canonical(path))
            .map(|text| Ok(decode_text(text.as_bytes().to_vec())))
    }))
}

/// The most `.lib` sections of a document that are parsed with it
const MAX_SECTIONS: usize = 200;

/// One text of a deck: a whole file, or a `.lib` section of one.
#[derive(Debug)]
pub struct DeckFile {
    /// The canonical path, by which files are compared
    pub path: PathBuf,
    /// The URI of the file for the editor: that of its open document,
    /// else the path as the deck reads it (under the folder of the
    /// document, links not followed)
    pub uri: String,
    /// The name of the section, for a `.lib` section
    pub section: Option<String>,
    pub text: Text,
    lines: OnceLock<LineIndex>,
    joins: OnceLock<Joins>,
}

/// The text of a file of a deck as the parser read it (its `\` lines
/// joined). The engine holds it with its parse; this reads it there.
#[derive(Debug)]
pub struct Text {
    document: Arc<Document>,
    file: usize,
}

impl Deref for Text {
    type Target = str;

    fn deref(&self) -> &str {
        self.document.file(self.file).text()
    }
}

/// A document (the root) with the files it includes, as the answers need
/// them: the texts and the index of their names. The engine parses it
/// ([`Document`]) and keeps the texts and its tables, not the parse tree.
#[derive(Debug)]
pub struct Deck {
    pub root: PathBuf,
    /// In the order of the deck, as the engine numbers them
    pub files: Vec<DeckFile>,
    pub index: Index,
    /// The parse of the engine
    document: Arc<Document>,
    /// How long the parse took
    pub parse_time: Duration,
    /// The count of the changes of the texts when the parse read them
    /// (see the server): a deck is that of the texts up to this change
    pub revision: u64,
    /// The texts of the editor that the parse read
    buffers: Buffers,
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
    /// sections that the document defines are parsed too (from the file on
    /// the disk), so that a library file shows what its sections hold.
    /// `uris` names the open documents: the deck is read under the name
    /// that the editor has for `root`, so the files it includes are named
    /// under the same folder.
    pub fn load(root: &Path, buffers: &Buffers, uris: &Uris, revision: u64) -> Deck {
        let named = uris
            .get(root)
            .and_then(|uri| uri::to_path(uri))
            .unwrap_or_else(|| root.to_path_buf());
        let started = Instant::now();
        let root_text = match buffers.get(root) {
            Some(text) => text.to_string(),
            None => std::fs::read(root)
                .map(|bytes| String::from_utf8_lossy(&bytes).into_owned())
                .unwrap_or_default(),
        };
        let sections = defined_sections(&root_text);
        let document = Arc::new(Document::load(&named, &sections, Some(&supply(buffers))));
        let files: Vec<DeckFile> = (0..document.files())
            .map(|file| {
                let read = document.file(file);
                let path = canonical(&read.path());
                let uri = match uris.get(&path) {
                    Some(uri) => uri.clone(),
                    None => uri::from_path(&normal(&read.path())),
                };
                DeckFile {
                    path,
                    uri,
                    section: read.section(),
                    text: Text {
                        document: document.clone(),
                        file,
                    },
                    lines: OnceLock::new(),
                    joins: OnceLock::new(),
                }
            })
            .collect();
        Deck {
            root: root.to_path_buf(),
            files,
            index: Index::new(document.clone()),
            document,
            parse_time: started.elapsed(),
            revision,
            buffers: buffers.clone(),
        }
    }

    /// The parse of the engine: its outline and its diagnostics
    pub fn document(&self) -> &Document {
        &self.document
    }

    /// The lines of file `file`
    pub fn lines(&self, file: usize) -> &LineIndex {
        let f = &self.files[file];
        f.lines
            .get_or_init(|| LineIndex::new(&f.text, self.index.base_line(file)))
    }

    /// The `\` joins of file `file`: where the text that the parser read
    /// differs from the lines of the editor (or of the file on the disk).
    fn joins(&self, file: usize) -> &Joins {
        let f = &self.files[file];
        f.joins.get_or_init(|| {
            let base = self.index.base_line(file);
            match self.buffers.get(&f.path) {
                Some(text) => Joins::find(text, &f.text, base),
                None => {
                    let bytes = std::fs::read(&f.path).unwrap_or_default();
                    Joins::find(&String::from_utf8_lossy(&bytes), &f.text, base)
                }
            }
        })
    }

    /// The place of the editor position `position` of the document `path`:
    /// in the `.lib` section that holds the line, else in the whole file.
    pub fn locate(&self, path: &Path, position: Position) -> Option<Place> {
        let holds = |file: &usize| {
            let (first, end) = self.lines(*file).file_lines();
            (first..end).contains(&position.line)
        };
        let of_path = |file: &usize| self.files[*file].path == path;
        let candidates = || (0..self.files.len()).filter(of_path).filter(holds);
        let file = candidates()
            .find(|f| self.files[*f].section.is_some())
            .or_else(|| candidates().next())?;
        let offset = match self.joins(file).offset(position) {
            Some(offset) => offset,
            None => self.lines(file).offset(&self.files[file].text, position)?,
        };
        Some(Place { file, offset })
    }

    /// The editor position of `place`
    pub fn position(&self, place: Place) -> Position {
        self.joins(place.file)
            .position(place.offset)
            .unwrap_or_else(|| {
                self.lines(place.file)
                    .position(&self.files[place.file].text, place.offset)
            })
    }

    /// The text of `span` of file `file`
    pub fn text(&self, file: usize, span: &Span) -> &str {
        self.files[file]
            .text
            .get(span.start..span.end())
            .unwrap_or_default()
    }

    /// The files of the deck that are the whole file or a section of the
    /// document `path`
    pub fn files_of<'a>(&'a self, path: &'a Path) -> impl Iterator<Item = usize> + 'a {
        (0..self.files.len()).filter(move |f| self.files[*f].path == path)
    }
}

/// The names of the sections that `text` defines: its `.lib <name>` lines
/// (a `.lib <file> <name>` line is a call), in order, each name once.
pub fn defined_sections(text: &str) -> Vec<String> {
    let mut names: Vec<String> = Vec::new();
    for line in text.lines() {
        let line = line.trim_start();
        let Some(rest) = line.strip_prefix('.') else {
            continue;
        };
        let mut words = rest[..rest.find('$').unwrap_or(rest.len())].split_whitespace();
        let command = words.next().unwrap_or_default().to_ascii_lowercase();
        if canonical_command(&command) != "lib" {
            continue;
        }
        if let (Some(name), None) = (words.next(), words.next())
            && !name.starts_with(['\'', '"'])
            && !names.iter().any(|n| n.eq_ignore_ascii_case(name))
            && names.len() < MAX_SECTIONS
        {
            names.push(name.to_owned());
        }
    }
    names
}
