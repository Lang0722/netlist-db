//! What a load reads: the deck, how its files are read, and the texts
//! that stand for files.
use std::{
    fmt, io,
    path::{Path, PathBuf},
    sync::Arc,
};

/// What [`crate::Netlist::load`] reads.
#[derive(Debug, Clone)]
pub struct LoadOptions {
    /// The top file of the deck.
    pub path: PathBuf,
    /// The definition to use as the root of the instance paths, for a bare
    /// netlist (definitions only). A plain name is the active top-level
    /// definition, else the one active nested definition with that name;
    /// `outer>cell` names a nested definition.
    pub top: Option<String>,
    /// `.lib` section overrides (another corner). When more than one
    /// matches a call, the first one is used.
    pub lib_override: Vec<LibOverride>,
    /// How line 1 of the top file is read.
    pub title_line: TitleLine,
}

impl LoadOptions {
    /// The options for the deck `path`: no `top`, no override, and
    /// `TitleLine::Auto`.
    pub fn new(path: impl Into<PathBuf>) -> Self {
        Self {
            path: path.into(),
            top: None,
            lib_override: Vec::new(),
            title_line: TitleLine::Auto,
        }
    }
}

/// How line 1 of a top file is read. HSPICE ignores line 1 of the top
/// file (the title line), also when it is a dot command (golden
/// `title_line`, `title_dot`). Included files never have a title line.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum TitleLine {
    /// Line 1 is the title line (with its `+` lines), unless it is blank,
    /// a comment, a `+` line or any dot command. A title that is also a
    /// well-formed element gives a warning. So a file that starts with a
    /// dot command reads all its statements, also when HSPICE would
    /// ignore that line (golden `title_dot`).
    NotDot,
    /// Line 1 is the title line, unless it starts (in any letter case,
    /// after spaces) with `.subckt`, `.macro`, `.lib`, `.inc`, `.include`,
    /// `.model`, `.prot` or `.protect`: such a file is a library that is
    /// loaded directly (an encrypted one starts with `.prot`), and line 1
    /// is parsed.
    ///
    /// When line 1 is the title line, a `+` line right after it is an
    /// error (HSPICE rejects the deck, golden `title_plus`), and its
    /// lines are skipped.
    Auto,
    /// Line 1 is the title line: it is not parsed.
    Yes,
    /// Line 1 is parsed like the other lines.
    No,
}

/// One `.lib` section override: a `.lib '<path>' <section>` call whose
/// file name (the last component of `<path>`) is the file name of `file`,
/// and whose section is `from`, loads the section `to` instead. Names are
/// compared in any letter case. Every other call keeps its section, also
/// another section of the same file (a deck that calls `tt` and `res_tt`
/// switches each one with its own override).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct LibOverride {
    pub file: PathBuf,
    pub from: String,
    pub to: String,
}

/// The texts that a caller gives in place of files (an editor gives its
/// open documents). The function gets the path of a file that is read as
/// a whole (the top file, or an include that is not a `.lib` section),
/// after the engine checked that an include names a regular file. It
/// gives `None` for a file that the engine reads from the disk, else the
/// text of the file, which the engine reads as it reads the bytes of a
/// file, or why the file cannot be read. The engine calls it on the
/// threads of the load, several at once.
#[derive(Clone)]
pub struct SupplyText(pub Arc<SupplyFn>);

/// The function of a [`SupplyText`]: the text of the file at a path, or
/// `None` for a file that the engine reads.
pub type SupplyFn = dyn Fn(&Path) -> Option<io::Result<Arc<str>>> + Send + Sync;

impl fmt::Debug for SupplyText {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str("SupplyText(..)")
    }
}
