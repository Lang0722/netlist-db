//! What an editor needs of a parse, from the engine: the C header
//! `../include/spice/editor.h` (`../src/editor/`).
//!
//! [`Document::load`] parses a document and the files it includes. The
//! engine keeps the texts and its tables (the words of each file with
//! what they were read as, the definitions and their levels, the outline,
//! the diagnostics), and a [`Document`] reads them in place: nothing is
//! copied. The rules of an editor over these tables (what a word names,
//! where it is defined) are the language server's.
//!
//! The tables are those of the header, field for field: see it for what
//! each one holds. Beside a document: the folds of a text ([`folds`]) and
//! the copy of a long file in parts ([`Split`]), which need no parse.

use crate::{
    SupplyText,
    engine::{arg, bytes_arg, ffi::Str, ffi::Supply, path_arg, path_of, supply},
};
use std::{
    ffi::c_void,
    path::{Path, PathBuf},
    ptr::{self, NonNull},
};

/// "None" for the number of a level, a file or a definition
pub const NONE: u32 = u32::MAX;

/// A text of a file: `len` bytes from byte `start`.
#[repr(C)]
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Span {
    pub start: usize,
    pub len: usize,
}

impl Span {
    /// The bytes `start..end`
    pub fn new(start: usize, end: usize) -> Span {
        Span {
            start,
            len: end - start,
        }
    }

    pub fn end(&self) -> usize {
        self.start + self.len
    }
}

/// `spice_level`
#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct Level {
    pub parent: u32,
    pub owner: u32,
}

/// The kinds of a [`Def`] (`spice_def_kind`)
pub mod def_kind {
    pub const SUBCKT: u32 = 0;
    pub const MODEL: u32 = 1;
    pub const PARAM: u32 = 2;
    pub const FUNC: u32 = 3;
    pub const PORT: u32 = 4;
}

/// `spice_def`
#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct Def {
    pub kind: u32,
    pub file: u32,
    pub level: u32,
    pub body: u32,
    pub ports: u32,
    pub name: Span,
    pub text: Span,
}

/// `spice_place`
#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct Place {
    pub file: u32,
    pub start: u32,
    pub len: u32,
}

/// The kinds of a [`Site`] (`spice_site_kind`)
pub mod site_kind {
    pub const CALLEE: u32 = 0;
    pub const PIN: u32 = 1;
    pub const MODEL: u32 = 2;
    pub const ELEMENT: u32 = 3;
    pub const NODE: u32 = 4;
    pub const KEY: u32 = 5;
    pub const CARD_KEY: u32 = 6;
    pub const EXPR: u32 = 7;
    pub const FUNCTION: u32 = 8;
    pub const MODEL_OR_VALUE: u32 = 9;
}

/// `spice_site`
#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct Site {
    pub start: u32,
    pub len: u32,
    pub level: u32,
    pub of: u32,
    pub kind_and_pin: u32,
}

/// `spice_statement`
#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct Statement {
    pub element_start: u32,
    pub element_len: u32,
    pub callee_start: u32,
    pub callee_len: u32,
}

/// `spice_extent`
#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct Extent {
    pub start: usize,
    pub end: usize,
    pub level: u32,
}

/// `spice_include_line`
#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct IncludeLine {
    pub line: u32,
    pub target: u32,
}

/// Whose value a [`ValueSite`] is (`spice_value_owner`)
pub mod value_owner {
    pub const PARAM: u32 = 0;
    pub const ELEMENT: u32 = 1;
    pub const ELEMENT_KEY: u32 = 2;
}

/// `spice_value_site`
#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct ValueSite {
    pub end: u32,
    pub owner_kind: u32,
    pub owner_start: u32,
    pub owner_len: u32,
    pub key_start: u32,
    pub key_len: u32,
}

/// A place of a file as it is written, before its `\\` lines are joined:
/// a line (from 0) and a byte of that line (`spice_text_place`)
#[repr(C)]
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct TextPlace {
    pub line: u32,
    pub column: usize,
}

/// `spice_text_range`
#[repr(C)]
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct TextRange {
    pub start: TextPlace,
    pub end: TextPlace,
}

/// The kinds of a [`Symbol`] (`spice_symbol_kind`)
pub mod symbol_kind {
    pub const SUBCKT: u32 = 0;
    pub const MODEL: u32 = 1;
    pub const PARAM: u32 = 2;
    pub const FUNC: u32 = 3;
    pub const INSTANCE: u32 = 4;
    pub const DEVICE: u32 = 5;
    pub const MORE: u32 = 6;
    pub const SECTION: u32 = 7;
}

/// An entry of the outline (`spice_symbol`): it is inside entry `parent`,
/// an earlier one ([`NONE`]: at the top).
#[derive(Debug, Clone, Copy)]
pub struct Symbol<'a> {
    pub kind: u32,
    pub parent: u32,
    pub file: u32,
    pub name: &'a str,
    pub detail: &'a str,
    pub range: TextRange,
    pub selection: TextRange,
}

/// A region of a text that an editor can fold (`spice_fold`): lines
/// `start` to `end`, from 0
#[repr(C)]
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Fold {
    pub start: u32,
    pub end: u32,
    /// A run of comment lines
    pub comment: bool,
}

/// An amount of text (`spice_split_size`)
#[repr(C)]
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct SplitSize {
    pub bytes: usize,
    pub lines: usize,
}

/// A piece of the original longer than the limit that cannot be split
/// (`spice_split_long`): in file `file` of the copy, from line `line`
/// (from 1)
#[repr(C)]
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct SplitLong {
    pub file: usize,
    pub line: usize,
    pub size: SplitSize,
}

/// The declarations of the header that only this module reads
mod ffi {
    use super::*;

    /// `spice_document_file`
    #[repr(C)]
    pub struct File {
        pub path: Str,
        pub section: Str,
        pub text: Str,
        pub level: u32,
        pub base_line: u32,
        pub has_title: bool,
        pub title: Span,
        pub sites: *const Site,
        pub site_count: usize,
        pub statements: *const Statement,
        pub statement_count: usize,
        pub extents: *const Extent,
        pub extent_count: usize,
        pub includes: *const IncludeLine,
        pub include_count: usize,
        pub values: *const ValueSite,
        pub value_count: usize,
    }

    /// `spice_symbol`
    #[repr(C)]
    pub struct Symbol {
        pub kind: u32,
        pub parent: u32,
        pub file: u32,
        pub name: Str,
        pub detail: Str,
        pub range: TextRange,
        pub selection: TextRange,
    }

    /// `spice_fault`
    #[repr(C)]
    pub struct Fault {
        pub file: u32,
        pub warning: bool,
        pub start: usize,
        pub end: usize,
        pub message: Str,
    }

    /// `spice_document_view`
    #[repr(C)]
    pub struct View {
        pub files: *const File,
        pub file_count: usize,
        pub levels: *const Level,
        pub level_count: usize,
        pub defs: *const Def,
        pub def_count: usize,
        pub globals: *const Place,
        pub global_count: usize,
        pub arguments: *const Span,
        pub functions: *const u32,
        pub function_count: usize,
        pub symbols: *const Symbol,
        pub symbol_count: usize,
        pub faults: *const Fault,
        pub fault_count: usize,
    }

    /// `spice_document_options`
    #[repr(C)]
    pub struct Options {
        pub path: Str,
        pub sections: *const Str,
        pub section_count: usize,
        pub supply: Option<Supply>,
        pub supply_context: *mut c_void,
    }

    /// `spice_split_file`
    #[repr(C)]
    pub struct SplitFile {
        pub name: Str,
        pub text: Str,
        pub size: SplitSize,
    }

    /// `spice_split_view`
    #[repr(C)]
    pub struct SplitView {
        pub files: *const SplitFile,
        pub file_count: usize,
        pub long_pieces: *const SplitLong,
        pub long_count: usize,
        pub error: Str,
    }

    /// `spice_document`, `spice_folds`, `spice_split`
    pub enum Document {}
    pub enum Folds {}
    pub enum Split {}

    unsafe extern "C" {
        pub fn spice_document_load(options: *const Options) -> *mut Document;
        pub fn spice_document_view_of(document: *const Document) -> *const View;
        pub fn spice_free_document(document: *mut Document);
        pub fn spice_document_place(
            document: *const Document,
            file: usize,
            offset: usize,
        ) -> TextPlace;
        pub fn spice_document_offset(
            document: *const Document,
            file: usize,
            place: TextPlace,
        ) -> usize;
        pub fn spice_document_end_line(document: *const Document, file: usize) -> u32;
        pub fn spice_document_line(document: *const Document, file: usize, line: u32) -> Str;
        pub fn spice_canonical_command(command: Str) -> Str;
        pub fn spice_folds_of(text: Str, limit: usize) -> *mut Folds;
        pub fn spice_folds_view(folds: *const Folds, count: *mut usize) -> *const Fold;
        pub fn spice_free_folds(folds: *mut Folds);
        pub fn spice_split_plan(path: Str, name: Str, text: Str, limit: SplitSize) -> *mut Split;
        pub fn spice_split_view_of(split: *const Split) -> *const SplitView;
        pub fn spice_free_split(split: *mut Split);
        pub fn spice_split_names(original: Str, file: Str) -> bool;
    }
}

/// The `count` items at `items`, which live as long as `'a`.
///
/// # Safety
/// `items` is a table of a live document (or null with no item), and
/// `'a` does not outlive the document.
unsafe fn table<'a, T>(items: *const T, count: usize) -> &'a [T] {
    if count == 0 {
        return &[];
    }
    // SAFETY: as the caller says.
    unsafe { std::slice::from_raw_parts(items, count) }
}

/// The bytes of `text`, as [`table`] gives the items of a table.
unsafe fn bytes<'a>(text: Str) -> &'a [u8] {
    // SAFETY: as the caller says.
    unsafe { table(text.text.cast::<u8>(), text.size) }
}

/// A parsed document: see the module. It is never changed, so several
/// threads can read it.
pub struct Document {
    loaded: NonNull<ffi::Document>,
    /// The tables of `loaded`, which live as long as it
    view: NonNull<ffi::View>,
}

// SAFETY: the engine never changes a loaded document, and frees it from
// any thread.
unsafe impl Send for Document {}
// SAFETY: as above.
unsafe impl Sync for Document {}

impl Drop for Document {
    fn drop(&mut self) {
        // SAFETY: the document is that of `spice_document_load`, and is
        // freed once.
        unsafe { ffi::spice_free_document(self.loaded.as_ptr()) }
    }
}

impl std::fmt::Debug for Document {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.write_str("Document")
    }
}

impl Document {
    /// Parses the document `path` and the files it includes; the texts of
    /// `texts` stand for their files. Line 1 of the document is its title
    /// line unless it starts a library file. Each of `sections`, `.lib`
    /// sections of the document, is parsed too, for itself, from the file
    /// on the disk. A file that cannot be read is a fault of the document.
    pub fn load(path: &Path, sections: &[String], texts: Option<&SupplyText>) -> Document {
        let sections: Vec<Str> = sections.iter().map(|section| arg(section)).collect();
        let options = ffi::Options {
            path: path_arg(path),
            sections: sections.as_ptr(),
            section_count: sections.len(),
            supply: texts.map(|_| supply as Supply),
            supply_context: texts.map_or(ptr::null_mut(), |t| ptr::from_ref(t).cast_mut().cast()),
        };
        // SAFETY: the options point to `path`, `sections` and `texts`,
        // which live until the load returns.
        let loaded = unsafe { ffi::spice_document_load(&options) };
        let loaded = NonNull::new(loaded).expect("memory for the document");
        // SAFETY: the document is live, and has a view.
        let view = unsafe { ffi::spice_document_view_of(loaded.as_ptr()) };
        let document = Document {
            loaded,
            view: NonNull::new(view.cast_mut()).expect("the view of the document"),
        };
        for file in 0..document.files() {
            // (`File::text` relies on it)
            let text = document.file(file).text_bytes();
            assert!(std::str::from_utf8(text).is_ok(), "the engine gives UTF-8");
        }
        document
    }

    fn view(&self) -> &ffi::View {
        // SAFETY: the view lives as long as the document, and never
        // changes.
        unsafe { self.view.as_ref() }
    }

    // SAFETY, for each table below: the view gives the tables of the
    // document, which live as long as it.

    /// The number of files of the document: the document itself, the
    /// files that it includes, then each of its sections with the files
    /// that it includes
    pub fn files(&self) -> usize {
        self.view().file_count
    }

    /// File `file` of the document
    pub fn file(&self, file: usize) -> File<'_> {
        let view = self.view();
        File(unsafe { &table(view.files, view.file_count)[file] })
    }

    pub fn levels(&self) -> &[Level] {
        let view = self.view();
        unsafe { table(view.levels, view.level_count) }
    }

    /// The definitions, in the order of the text
    pub fn defs(&self) -> &[Def] {
        let view = self.view();
        unsafe { table(view.defs, view.def_count) }
    }

    /// The names of the `.global` statements
    pub fn globals(&self) -> &[Place] {
        let view = self.view();
        unsafe { table(view.globals, view.global_count) }
    }

    /// The arguments of the `.param` function number `function`, in the
    /// file of the function
    pub fn arguments(&self, function: u32) -> &[Span] {
        let view = self.view();
        let starts = unsafe { table(view.functions, view.function_count + 1) };
        let (first, end) = (starts[function as usize], starts[function as usize + 1]);
        let arguments = unsafe { table(view.arguments, starts[view.function_count] as usize) };
        &arguments[first as usize..end as usize]
    }

    /// The outline of the document
    pub fn symbols(&self) -> impl Iterator<Item = Symbol<'_>> + '_ {
        let view = self.view();
        let symbols = unsafe { table(view.symbols, view.symbol_count) };
        symbols.iter().map(|symbol| Symbol {
            kind: symbol.kind,
            parent: symbol.parent,
            file: symbol.file,
            // SAFETY: the engine gives UTF-8 (texts of the files, and its
            // own words).
            name: unsafe { std::str::from_utf8_unchecked(bytes(symbol.name)) },
            detail: unsafe { std::str::from_utf8_unchecked(bytes(symbol.detail)) },
            range: symbol.range,
            selection: symbol.selection,
        })
    }

    /// The place as written of byte `offset` of the text of file `file`
    pub fn place(&self, file: usize, offset: usize) -> TextPlace {
        // SAFETY: the document is live; `file` is one of its files.
        assert!(file < self.files());
        unsafe { ffi::spice_document_place(self.loaded.as_ptr(), file, offset) }
    }

    /// The byte of the text of file `file` at the place as written
    /// `place`; `None` for a line that the text does not cover
    pub fn offset(&self, file: usize, place: TextPlace) -> Option<usize> {
        assert!(file < self.files());
        // SAFETY: as for `place`.
        let offset = unsafe { ffi::spice_document_offset(self.loaded.as_ptr(), file, place) };
        (offset != usize::MAX).then_some(offset)
    }

    /// The lines of file `file` that its text covers: from the first to
    /// the one after the last
    pub fn lines(&self, file: usize) -> (u32, u32) {
        assert!(file < self.files());
        // SAFETY: as for `place`.
        let end = unsafe { ffi::spice_document_end_line(self.loaded.as_ptr(), file) };
        (self.file(file).base_line(), end)
    }

    /// Line `line` of file `file` as it is written, without its line
    /// break; `None` for a line that the text does not cover
    pub fn line(&self, file: usize, line: u32) -> Option<&str> {
        assert!(file < self.files());
        // SAFETY: as for `place`; the line lives as long as the document,
        // and is UTF-8 as its text is.
        unsafe {
            let text = ffi::spice_document_line(self.loaded.as_ptr(), file, line);
            (!text.text.is_null()).then(|| std::str::from_utf8_unchecked(bytes(text)))
        }
    }

    /// The diagnostics, in the order of the files
    pub fn faults(&self) -> impl Iterator<Item = Fault> + '_ {
        let view = self.view();
        let faults = unsafe { table(view.faults, view.fault_count) };
        faults.iter().map(|fault| Fault {
            file: fault.file as usize,
            warning: fault.warning,
            start: fault.start,
            end: fault.end,
            message: String::from_utf8_lossy(unsafe { bytes(fault.message) }).into_owned(),
        })
    }
}

/// A diagnostic with the text that it is about: the bytes `start..end`
/// of file `file` (`spice_fault`)
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Fault {
    pub file: usize,
    /// Else an error
    pub warning: bool,
    pub start: usize,
    pub end: usize,
    pub message: String,
}

/// One text of a document, a whole file or a `.lib` section of one, with
/// the tables of its words (`spice_document_file`)
#[derive(Clone, Copy)]
pub struct File<'a>(&'a ffi::File);

// SAFETY, for each text and table below: they are those of a file of a
// live document, and live as long as it.
impl<'a> File<'a> {
    /// The path of the file as the deck reads it
    pub fn path(&self) -> PathBuf {
        path_of(self.0.path)
    }

    /// The name of the section, for a `.lib` section
    pub fn section(&self) -> Option<String> {
        let section = self.0.section;
        (!section.text.is_null())
            .then(|| String::from_utf8_lossy(unsafe { bytes(section) }).into_owned())
    }

    fn text_bytes(&self) -> &'a [u8] {
        unsafe { bytes(self.0.text) }
    }

    /// The text that the parser read, its `\` lines joined
    pub fn text(&self) -> &'a str {
        // SAFETY: `Document::load` checked that the text is UTF-8.
        unsafe { std::str::from_utf8_unchecked(self.text_bytes()) }
    }

    /// The level that the file was read into
    pub fn level(&self) -> Option<usize> {
        (self.0.level != NONE).then_some(self.0.level as usize)
    }

    /// The number of lines of the file before its text
    pub fn base_line(&self) -> u32 {
        self.0.base_line
    }

    /// The title line of the file, when it has one
    pub fn title(&self) -> Option<Span> {
        self.0.has_title.then_some(self.0.title)
    }

    /// Sorted by start
    pub fn sites(&self) -> &'a [Site] {
        unsafe { table(self.0.sites, self.0.site_count) }
    }

    pub fn statements(&self) -> &'a [Statement] {
        unsafe { table(self.0.statements, self.0.statement_count) }
    }

    pub fn extents(&self) -> &'a [Extent] {
        unsafe { table(self.0.extents, self.0.extent_count) }
    }

    pub fn includes(&self) -> &'a [IncludeLine] {
        unsafe { table(self.0.includes, self.0.include_count) }
    }

    /// Sorted by end
    pub fn values(&self) -> &'a [ValueSite] {
        unsafe { table(self.0.values, self.0.value_count) }
    }
}

/// The command that `command`, a dot command in lowercase without its
/// dot, stands for: `inc` is `include`, `sub` is `subckt`. A word that is
/// no short form is given back as it is.
pub fn canonical_command(command: &str) -> &str {
    // SAFETY: the engine reads `command` during the call, and gives it
    // back or a text of its own that lives as long as the program; both
    // are UTF-8.
    unsafe {
        let name = ffi::spice_canonical_command(arg(command));
        if name.text == command.as_ptr().cast() {
            command
        } else {
            std::str::from_utf8_unchecked(bytes(name))
        }
    }
}

/// The folds of `text`, a file as it is written, at most `limit` of them
/// (see `spice_folds_of`)
pub fn folds(text: &str, limit: usize) -> Vec<Fold> {
    // SAFETY: the engine reads `text` during the call; the folds live until
    // they are freed, after they are copied.
    unsafe {
        let found = ffi::spice_folds_of(arg(text), limit);
        assert!(!found.is_null(), "memory for the folds");
        let mut count = 0;
        let folds = table(ffi::spice_folds_view(found, &mut count), count).to_vec();
        ffi::spice_free_folds(found);
        folds
    }
}

/// The copy of a file in parts that an editor takes, as the engine plans
/// it (`spice_split_plan`): the texts of its files, which the caller
/// writes.
pub struct Split {
    split: NonNull<ffi::Split>,
    view: NonNull<ffi::SplitView>,
}

impl Drop for Split {
    fn drop(&mut self) {
        // SAFETY: the split is that of `spice_split_plan`, freed once.
        unsafe { ffi::spice_free_split(self.split.as_ptr()) }
    }
}

/// A file of a [`Split`]
#[derive(Debug, Clone, Copy)]
pub struct SplitFile<'a> {
    pub name: &'a str,
    pub text: &'a [u8],
    /// How much of the original it holds
    pub size: SplitSize,
}

impl Split {
    /// The copy of `text`, the bytes of the file `name` (without its
    /// folder), in parts that hold at most `limit` of it each; `path`
    /// names the file in the error of a text within the limit.
    pub fn plan(path: &str, name: &str, text: &[u8], limit: SplitSize) -> Split {
        // SAFETY: the engine reads the arguments during the call.
        let split = unsafe { ffi::spice_split_plan(arg(path), arg(name), bytes_arg(text), limit) };
        let split = NonNull::new(split).expect("memory for the split");
        // SAFETY: the split is live, and has a view.
        let view = unsafe { ffi::spice_split_view_of(split.as_ptr()) };
        Split {
            split,
            view: NonNull::new(view.cast_mut()).expect("the view of the split"),
        }
    }

    fn view(&self) -> &ffi::SplitView {
        // SAFETY: the view lives as long as the split, and never changes.
        unsafe { self.view.as_ref() }
    }

    /// Why there is no copy
    pub fn error(&self) -> Option<String> {
        let error = self.view().error;
        // SAFETY: a text of the live split.
        (!error.text.is_null())
            .then(|| String::from_utf8_lossy(unsafe { bytes(error) }).into_owned())
    }

    /// The file that includes the parts, then the parts in their order
    pub fn files(&self) -> impl Iterator<Item = SplitFile<'_>> + '_ {
        let view = self.view();
        // SAFETY: the tables and texts of the live split; the names are
        // the engine's, of a name that was UTF-8.
        let files = unsafe { table(view.files, view.file_count) };
        files.iter().map(|file| SplitFile {
            name: unsafe { std::str::from_utf8_unchecked(bytes(file.name)) },
            text: unsafe { bytes(file.text) },
            size: file.size,
        })
    }

    /// The pieces longer than the limit that stay whole
    pub fn long_pieces(&self) -> &[SplitLong] {
        let view = self.view();
        // SAFETY: a table of the live split.
        unsafe { table(view.long_pieces, view.long_count) }
    }
}

/// Whether `file` is the name of a file that a split of `original` writes
pub fn split_names(original: &str, file: &str) -> bool {
    // SAFETY: the engine reads the names during the call.
    unsafe { ffi::spice_split_names(arg(original), arg(file)) }
}
