//! How a file is read and parsed: claimed once (also under other spellings
//! of its path), read (one reading shared by the sections of a library
//! file), decoded, cut to its `.lib` section, and parsed into its levels.
use super::super::{
    TitleLine,
    blocks::Blocks,
    file_text::{DecodedText, decode, is_raw_byte, join_continued_lines},
    levels::{IncludeResult, parse_file_levels},
    manager::ParseManager,
    title::read_title,
};
use super::lib_section::{match_lib, without_section_lines};
use super::start_include;
use crate::{
    err::{ParseError, ParseErrorInner},
    parse_tree::{LocalAST, Segment},
    span::{FileId, ParsedId, Pos, span},
};
use alloc::sync::Arc;
use std::{
    ops::Deref,
    path::{Path, PathBuf},
};

/// Parses the file `file_id`. `title` is the title-line mode of a top
/// file, `None` for an included file.
///
/// A file (or `.lib` section) is parsed once, also when its paths are
/// spelled in other ways (they are compared in canonical form), and every
/// include of it gets that parse, so an include cycle (`a` includes `b`,
/// `b` includes `a`) ends here. The cycle is not an error of the parse: which include line
/// closes it depends on the order in which the files are read, so it is
/// found by the walks that follow the includes in document order
/// (`Files::build`, and the query crate's lowering).
pub(in crate::parser) async fn read_include(
    manager: Arc<ParseManager>,
    file_id: FileId,
    include_pos: Option<Pos>,
    title: Option<TitleLine>,
) -> Result<ParsedId, Box<(FileId, ParseError)>> {
    let canonical = file_id.canonical();
    let parsed_id = match claim(&manager, &file_id, canonical.as_ref()).await {
        Claim::Known(parsed_id) => return Ok(parsed_id),
        Claim::New(parsed_id) => parsed_id,
    };
    let reader = if title.is_none() {
        Reader::Include
    } else {
        Reader::Top
    };
    let source = match load_source(&manager, &file_id, reader).await {
        Ok(source) => source,
        Err(e) => {
            // (a file that cannot be read is released, so that each include
            // of it reports the error)
            release(&manager, &file_id, canonical.as_ref()).await;
            return Err(Box::new((file_id, e.with(include_pos))));
        }
    };
    let lone_cr_note = source
        .lone_cr
        .map(|line| ParseErrorInner::LoneCr { line }.with(None));
    let encoding_note = source.non_utf8.map(|line| {
        ParseErrorInner::Encoding(format!(
            "The file is not valid UTF-8: each byte that is not UTF-8 was read as a private \
             character (the first one on line {line})"
        ))
        .with(None)
    });
    // (a supplied text is joined already: `decode_text` joins)
    let file_ctx = match source.joins {
        Joins::Done => source.text,
        Joins::ToDo => join_continued_lines(source.text),
    };
    let top = title.is_some();
    // Only a whole file has a title line, not a `.lib` section.
    let mode = title
        .filter(|_| matches!(file_id, FileId::Include { .. }))
        .unwrap_or(TitleLine::No);
    let title = read_title(span(&file_ctx, source.line_offset), mode);
    let mut head = LocalAST::default();
    head.errors.extend(encoding_note);
    head.errors.extend(lone_cr_note);
    head.errors.extend(title.error);
    head.title = title.text;
    let i = title.rest;
    // the folder of the file, where its includes are looked for first
    let mut work_dir = file_id.path().to_path_buf();
    work_dir.pop();
    // `parse_file_levels` records statement errors inside the AST and does
    // not fail
    let mut res = {
        let blocks = if top {
            Blocks::new_top(i)
        } else {
            Blocks::new(i)
        }
        .skip_prot(manager.skip_prot());
        parse_file_levels(&blocks, i, top, |file_name, section, pos| {
            start_include(&manager, &work_dir, file_name, section, pos)
        })
    };
    res.title = title.info;
    res.non_utf8 = source.non_utf8;
    if !head.is_empty() {
        res.segments.insert(0, Segment::Local(Box::new(head)));
    }
    manager
        .file_storage
        .lock()
        .await
        .update_ctx(&parsed_id, file_ctx, res);
    Ok(parsed_id)
}

/// Whether a parse of a file is its first one
enum Claim {
    /// The file was claimed earlier: this is its parse.
    Known(ParsedId),
    /// The file is claimed here, and is to be parsed.
    New(ParsedId),
}

/// Claims `file_id` (whose canonical path is `canonical`) before it is read:
/// a file included from several places at once is read and parsed once. One
/// file can also be reached by paths spelled in other ways (`sub/../main.sp`,
/// a link): it is one file with one parse, so an include cycle through such a
/// path is seen too.
async fn claim(manager: &ParseManager, file_id: &FileId, canonical: Option<&FileId>) -> Claim {
    let mut storage = manager.file_storage.lock().await;
    let known = storage
        .existed(file_id)
        .or_else(|| canonical.and_then(|c| storage.existed(c)));
    if let Some(parsed_id) = known {
        storage.alias(file_id.clone(), parsed_id);
        return Claim::Known(parsed_id);
    }
    let parsed_id = storage.new_file(file_id.clone());
    if let Some(canonical) = canonical {
        storage.alias(canonical.clone(), parsed_id);
    }
    Claim::New(parsed_id)
}

/// Undoes the [`claim`] of a file that could not be read
async fn release(manager: &ParseManager, file_id: &FileId, canonical: Option<&FileId>) {
    let mut storage = manager.file_storage.lock().await;
    storage.id2idx.remove(file_id);
    if let Some(canonical) = canonical {
        storage.id2idx.remove(canonical);
    }
}

/// Who reads a file
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Reader {
    /// The parse of a top file: the path is read as it is.
    Top,
    /// An include line, which must name a regular file.
    Include,
}

/// What [`read_source`] gives: the bytes of a file, or the text that the
/// caller supplied for it (`ParseOptions::supply`).
enum Source {
    Bytes(Vec<u8>),
    Supplied(DecodedText),
}

/// How much of a file a read is for.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum ReadFor {
    /// The whole file: its text can be supplied (`ParseOptions::supply`).
    Whole,
    /// The `.lib` sections of a library file.
    Sections,
}

/// The text of `path`: for a [`ReadFor::Whole`] read, the text that
/// `ParseOptions::supply` gives for it, else its bytes. An include line must name a regular file: a device or a FIFO
/// can give text with no end, or no text.
async fn read_source(
    manager: &ParseManager,
    path: &Path,
    reader: Reader,
    read_for: ReadFor,
) -> std::io::Result<Source> {
    let _open = manager
        .open_files
        .acquire()
        .await
        .map_err(std::io::Error::other)?;
    if reader == Reader::Include && !tokio::fs::metadata(path).await?.is_file() {
        return Err(std::io::Error::new(
            std::io::ErrorKind::InvalidInput,
            "not a regular file",
        ));
    }
    if read_for == ReadFor::Whole
        && let Some(supply) = &manager.supply
    {
        let supply = supply.0.clone();
        let at = path.to_path_buf();
        let supplied = tokio::task::spawn_blocking(move || supply(&at))
            .await
            .map_err(std::io::Error::other)?;
        if let Some(text) = supplied {
            return text.map(Source::Supplied);
        }
    }
    tokio::fs::read(path).await.map(Source::Bytes)
}

/// The text of `source`: its bytes decoded, or the text supplied for it.
fn decoded(source: Source) -> (DecodedText, Joins) {
    match source {
        Source::Bytes(bytes) => (decode(bytes), Joins::ToDo),
        Source::Supplied(text) => (text, Joins::Done),
    }
}

/// Whether the `\` joins of a text are made.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Joins {
    /// The text that the caller supplied (`decode_text` joins).
    Done,
    /// The text that [`decode`] gives.
    ToDo,
}

/// The text of a file read, as [`decode`] gives it: its own (read here,
/// or supplied), or shared by the sections loaded from a library file
enum LibText {
    Own(DecodedText, Joins),
    Shared(Arc<DecodedText>),
}

impl Deref for LibText {
    type Target = DecodedText;

    fn deref(&self) -> &DecodedText {
        match self {
            Self::Own(decoded, _) => decoded,
            Self::Shared(shared) => shared,
        }
    }
}

impl LibText {
    fn into_text(self) -> (String, Joins) {
        match self {
            Self::Own(decoded, joins) => (decoded.text, joins),
            Self::Shared(shared) => (shared.text.clone(), Joins::ToDo),
        }
    }
}

/// The text of the file `file_id`, read by `reader`. The sections of a
/// library file share one reading of it.
async fn load_text(
    manager: &ParseManager,
    file_id: &FileId,
    reader: Reader,
) -> std::io::Result<LibText> {
    let file_path = file_id.path();
    match file_id {
        FileId::Section { .. } => {
            let cell = manager
                .lib_text
                .lock()
                .await
                .entry(file_path.to_path_buf())
                .or_default()
                .clone();
            cell.get_or_init(|| async {
                read_source(manager, file_path, Reader::Include, ReadFor::Sections)
                    .await
                    .map(|source| Arc::new(decoded(source).0))
                    .map_err(|e| (e.kind(), e.to_string()))
            })
            .await
            .clone()
            .map(LibText::Shared)
            .map_err(|(kind, msg)| std::io::Error::new(kind, msg))
        }
        FileId::Include { .. } => read_source(manager, file_path, reader, ReadFor::Whole)
            .await
            .map(|source| {
                let (text, joins) = decoded(source);
                LibText::Own(text, joins)
            }),
    }
}

/// The text that the parse of a file (or of a `.lib` section) reads, and the
/// lines of the file where [`decode`] found something to report.
struct SourceText {
    text: String,
    joins: Joins,
    /// The number of lines of the file before `text` (from 0)
    line_offset: u32,
    /// The first line that a lone CR ends
    lone_cr: Option<u32>,
    /// The first line with a byte that is not UTF-8
    non_utf8: Option<u32>,
}

/// The text that the parse of `file_id` reads, read by `reader`: the whole
/// file, or its `.lib` section. The lines of a section are counted in the
/// file, and only what is inside the section is reported.
async fn load_source(
    manager: &ParseManager,
    file_id: &FileId,
    reader: Reader,
) -> Result<SourceText, ParseErrorInner> {
    let text = load_text(manager, file_id, reader).await?;
    let FileId::Section { path, section } = file_id else {
        let lone_cr = text.lone_cr.first().copied();
        let non_utf8 = text.first_non_utf8;
        let (text, joins) = text.into_text();
        return Ok(SourceText {
            text,
            joins,
            line_offset: 0,
            lone_cr,
            non_utf8,
        });
    };
    let Some((body, line_offset)) = match_lib(&text.text, section) else {
        return Err(ParseErrorInner::NoLibSection {
            path: path.clone(),
            section: section.clone(),
        });
    };
    // in a `.lib` section, its first lone CR (the lines outside the section
    // are not read)
    let first = line_offset.saturating_add(1);
    let all = &text.lone_cr;
    let lone_cr = all.get(all.partition_point(|&l| l < first)).copied();
    let lone_cr = lone_cr.filter(|&l| {
        let lines = body.matches('\n').count();
        l as usize <= first as usize + lines
    });
    let body = without_section_lines(body);
    // in a `.lib` section, its first bad line (the bytes outside the
    // section are not read)
    let non_utf8 = text.first_non_utf8.and_then(|_| {
        let at = body.find(is_raw_byte)?;
        let lines = body[..at].matches('\n').count();
        Some(line_offset.saturating_add(1 + u32::try_from(lines).unwrap_or(u32::MAX)))
    });
    Ok(SourceText {
        text: body,
        joins: Joins::ToDo,
        line_offset,
        lone_cr,
        non_utf8,
    })
}

#[inline]
pub(super) async fn include(
    manager: Arc<ParseManager>,
    file_path: PathBuf,
    section: Option<String>,
    include_pos: Option<Pos>,
    res: IncludeResult,
) {
    let file_id = if let Some(section) = section {
        FileId::Section {
            path: file_path.clone(),
            section,
        }
    } else {
        FileId::Include {
            path: file_path.clone(),
        }
    };
    let _res = read_include(manager, file_id, include_pos, None).await;
    res.set(_res.map_err(|failed| failed.1)).unwrap();
}
