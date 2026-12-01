//! The parser of HSPICE netlists: it reads the top files and the files they
//! include, each one once, into the parse structure (`Parsed`, `Files`).
mod blocks;
mod cmds;
mod commands;
mod data_mc;
pub use data_mc::*;
mod data_meas;
pub use data_meas::*;
mod data_sweep;
pub use data_sweep::*;
mod include;
mod instance;
mod levels;
mod lib_line;
mod lines;
mod manager;
mod prot;
mod source;
mod statement;
mod subckt;
mod title;
mod tokens;

pub use commands::canonical_cmd;
pub use include::{IncludeLimits, IncludeStep, MAX_INCLUDE_DEPTH};
use include::{read_include, search_includes};
use manager::{ParseManager, spawn};
pub(crate) use source::is_raw_byte;
use std::{
    mem,
    path::{Path, PathBuf},
};
pub use subckt::MAX_NESTING;
pub(crate) use tokens::{is_formula_text, is_number_list, number_prefix};

use crate::{
    Files, Parsed,
    ast::{ASTBuilder, LocalAST, Segment},
    err::{ParseError, ParseErrorInner},
    span::{FileId, FileStorage, ParsedId},
};

const BEGIN_TITLE: &str = ".TITLE";

/// How line 1 of a top file is read. HSPICE ignores line 1 of the top
/// file (the title line), also when it is a dot command (golden
/// `title_line`, `title_dot`). Included files never have a title line.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum TitleLine {
    /// Line 1 is the title line (with its `+` lines), unless it is blank, a
    /// comment, a `+` line or any dot command. Its text goes to
    /// [`crate::AST::title`], and a title that is also a well-formed element
    /// gives a `TitleIsElement` warning. So a file that starts with a dot
    /// command reads all its statements, also when HSPICE would ignore that
    /// line (golden `title_dot`). This is the mode of [`parse_top_multi`].
    NotDot,
    /// Line 1 is the title line, unless it starts (in any letter case,
    /// after spaces) with `.subckt`, `.macro`, `.lib`, `.inc`, `.include`,
    /// `.model`, `.prot` or `.protect`: such a file is a library that is
    /// loaded directly (an encrypted one starts with `.prot`), and line 1
    /// is parsed.
    ///
    /// When line 1 is the title line, a `+` line right after it is one
    /// `PlusAfterTitle` error (HSPICE rejects the deck, golden
    /// `title_plus`), and its lines are skipped.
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

/// Options of [`parse_top_multi_with`].
#[derive(Debug, Clone)]
pub struct ParseOptions {
    /// How line 1 of each top file is read.
    pub title_line: TitleLine,
    /// `.lib` section overrides. When more than one matches a call, the
    /// first one is used. [`Parsed::lib_override_matched`] tells which
    /// ones matched a call.
    pub lib_override: Vec<LibOverride>,
    /// `false`: a plain `.prot` region is read as usual (HSPICE uses the
    /// definitions in it, golden `prot_subckt`, `prot_param`), and only a
    /// `.prot freelib` block, which HSPICE alone can read, is skipped with an
    /// `Encrypted` warning. `true`: the text of every `.prot` region is
    /// skipped, and `LocalAST::protected` records its lines.
    pub skip_prot: bool,
}

impl Default for ParseOptions {
    /// The options of [`parse_top_multi`]: line 1 follows
    /// [`TitleLine::NotDot`], no `.lib` section is overridden, and a plain
    /// `.prot` region is read.
    #[inline]
    fn default() -> Self {
        Self {
            title_line: TitleLine::NotDot,
            lib_override: Vec::new(),
            skip_prot: false,
        }
    }
}

/// When ParseError come form the included file,
/// also return the ASTBuilder, to recover the error
fn error2ast(err: ParseError) -> ASTBuilder {
    let mut ast = ASTBuilder::new();
    let mut local = LocalAST::default();
    local.errors.push(err);
    ast.segments.push(Segment::Local(Box::new(local)));
    ast
}

/// Parses the top files `file_ids` and the files they include, with the
/// default options (see [`ParseOptions::default`]).
pub async fn parse_top_multi<I: Iterator<Item = FileId>>(file_ids: I) -> (Parsed, Files) {
    parse_top_multi_with(file_ids, &ParseOptions::default()).await
}

/// Parses the top files `file_ids` and the files they include, with `opts`.
pub async fn parse_top_multi_with<I: Iterator<Item = FileId>>(
    file_ids: I,
    opts: &ParseOptions,
) -> (Parsed, Files) {
    let file_ids: Vec<FileId> = file_ids.collect();
    let mut roots: Vec<PathBuf> = file_ids
        .iter()
        .filter_map(|id| id.path().parent().map(Path::to_path_buf))
        .collect();
    roots.dedup();
    roots.extend(std::env::current_dir());
    let (manager, done_rx) = ParseManager::with_options(opts, roots);
    let title = opts.title_line;
    // Hold a guard while the top-level files are parsed: the includes of one
    // file may all finish while another top-level file has not spawned its
    // includes yet, and the count must not reach zero (the "done" signal)
    // before every top-level file has been parsed.
    let top_guard = manager.task_guard();
    let handles: Vec<_> = file_ids
        .into_iter()
        .map(|file_id| {
            let handle = spawn({
                let manager = manager.clone();
                let file_id = file_id.clone();
                async move { read_include(manager, file_id, None, Some(title)).await }
            });
            (file_id, handle)
        })
        .collect();
    let mut tops = Vec::with_capacity(handles.len());
    for (file_id, handle) in handles {
        tops.push(match handle.await {
            Ok(res) => res,
            Err(e) => Err(Box::new((
                file_id,
                ParseErrorInner::Internal(format!("parser task failed: {e}")).with(None),
            ))),
        });
    }
    drop(top_guard);
    manager.wait(done_rx).await;
    let top_files: Vec<ParsedId> = tops
        .iter()
        .filter_map(|top| top.as_ref().ok().copied())
        .collect();
    search_includes(&manager, &top_files).await;
    let mut guard = manager.file_storage.lock().await;
    let FileStorage {
        file: mut files,
        parsed: mut inner,
        id2idx,
    } = mem::take(&mut *guard);
    // A top-level file that failed to load becomes an error-only entry: the
    // error is reported, and the other top-level files are still built.
    let top_ids = tops
        .into_iter()
        .map(|top| match top {
            Ok(parsed_id) => parsed_id,
            Err(failed) => {
                let (file_id, e) = *failed;
                let parsed_id = ParsedId(inner.len());
                inner.push((file_id, error2ast(e)));
                files.push(String::new());
                parsed_id
            }
        })
        .collect();
    (
        Parsed {
            top_ids,
            id2idx,
            inner,
            lib_override_matched: manager.lib_override_matched(),
        },
        Files { inner: files },
    )
}

#[tokio::test]
async fn test_top() {
    crate::hierarchy::test::init_logger();
    let (parsed, files) = parse_top_multi(
        [FileId::Include {
            path: PathBuf::from("tests/top.sp"),
        }]
        .into_iter(),
    )
    .await;
    println!("{parsed:?}");
    println!("{files:?}");
}
#[cfg(test)]
mod recover_tests;

/// Statements and parse options: `.param` functions,
/// `.global`, `.prot` regions, `.alter`, the title line, `.lib` overrides
/// and analysis commands.
#[cfg(test)]
mod statement_tests;

/// `.lib` override triples, `.endl` in
/// comments, deep `.subckt` nesting, `.macro`/`.eom`, and the title line.
#[cfg(test)]
mod lib_nesting_title_tests;

/// The lines after `.end`, and files that are not valid UTF-8.
#[cfg(test)]
mod end_and_utf8_tests;
