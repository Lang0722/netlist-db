//! A deck as the server holds it: a document and the files it includes,
//! their texts, the index of their names, and the places in them.
use crate::{
    index::Index,
    joins::Joins,
    lines::{LineIndex, Position},
    uri::{self, canonical, normal},
};
use netlist_db::{
    FileId, ParseOptions, Parsed, Span, TitleLine,
    parser::{SupplyText, canonical_cmd, decode_text, parse_top_multi_with},
};
use std::{
    collections::HashMap,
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
    pub text: String,
    lines: OnceLock<LineIndex>,
    joins: OnceLock<Joins>,
}

/// A document (the root) with the files it includes, as the answers need
/// them: the texts and the index of their names. The parse tree is not
/// a part of it (see [`Deck::load`]).
#[derive(Debug)]
pub struct Deck {
    pub root: PathBuf,
    /// By the parser's `ParsedId`
    pub files: Vec<DeckFile>,
    pub index: Index,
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
    ///
    /// The parse tree comes with the deck, for what else is made from it
    /// ([`crate::parse`]); the deck does not hold it.
    pub fn load(
        runtime: &tokio::runtime::Runtime,
        root: &Path,
        buffers: &Buffers,
        uris: &Uris,
        revision: u64,
    ) -> (Deck, Parsed) {
        let named = uris
            .get(root)
            .and_then(|uri| uri::to_path(uri))
            .unwrap_or_else(|| root.to_path_buf());
        let started = Instant::now();
        let options = ParseOptions {
            title_line: TitleLine::Auto,
            supply: Some(supply(buffers)),
            ..ParseOptions::default()
        };
        let root_text = match buffers.get(root) {
            Some(text) => text.to_string(),
            None => std::fs::read(root)
                .map(|bytes| String::from_utf8_lossy(&bytes).into_owned())
                .unwrap_or_default(),
        };
        let tops =
            std::iter::once(FileId::Include {
                path: named.clone(),
            })
            .chain(defined_sections(&root_text).into_iter().map(|section| {
                FileId::Section {
                    path: named.clone(),
                    section,
                }
            }));
        let (parsed, texts) = runtime.block_on(parse_top_multi_with(tops, &options));
        let files: Vec<DeckFile> = parsed
            .inner
            .iter()
            .zip(texts.inner)
            .map(|((id, _), text)| {
                let path = canonical(id.path());
                let uri = match uris.get(&path) {
                    Some(uri) => uri.clone(),
                    None => uri::from_path(&normal(id.path())),
                };
                (id, text, path, uri)
            })
            .map(|(id, text, path, uri)| DeckFile {
                path,
                uri,
                section: match id {
                    FileId::Section { section, .. } => Some(section.clone()),
                    FileId::Include { .. } => None,
                },
                text,
                lines: OnceLock::new(),
                joins: OnceLock::new(),
            })
            .collect();
        let index = Index::build(&parsed, &files);
        let deck = Deck {
            root: root.to_path_buf(),
            files,
            index,
            parse_time: started.elapsed(),
            revision,
            buffers: buffers.clone(),
        };
        (deck, parsed)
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
        if canonical_cmd(&command) != "lib" {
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
