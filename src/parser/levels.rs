//! The structure of one file: its statements, in segments, and its `.subckt`
//! bodies, nested. The open bodies are a stack of levels.
use alloc::sync::Arc;
use std::{mem, path::Path, sync::OnceLock};

use super::blocks::Blocks;
use super::file_text::statement_lines;
use super::statement::{Step, local_ast};
use super::subckt::Open;
use crate::{
    err::{ParseError, ParseErrorInner},
    parse_tree::{ASTBuilder, AfterEnd, LocalAST, Segment, SubcktBuilder},
    span::{LocatedSpan, ParsedId, Pos, Span},
};

/// Where the parse of an included file puts its result
pub(super) type IncludeResult = Arc<OnceLock<Result<ParsedId, ParseError>>>;

/// One open level of a file: the file level, or a `.subckt` body.
struct Level<'a> {
    /// The `.subckt` header of the body, `None` at file level.
    open: Option<Open<'a>>,
    /// The segments of this level so far.
    ast: ASTBuilder,
    /// The statements after the last segment.
    local: LocalAST,
}

impl<'a> Level<'a> {
    fn new(open: Option<Open<'a>>) -> Self {
        Self {
            open,
            ast: ASTBuilder::new(),
            local: LocalAST::default(),
        }
    }

    /// Ends the current `LocalAST`: it becomes a segment when it has
    /// something in it.
    fn flush(&mut self) {
        if !self.local.is_empty() {
            let local = mem::take(&mut self.local);
            self.ast.segments.push(Segment::Local(Box::new(local)));
        }
    }

    /// The finished `.subckt` of a body level, whose text ends at byte
    /// `end`.
    fn into_subckt(mut self, end: usize) -> SubcktBuilder {
        self.flush();
        let open = self.open.expect("a body level");
        let header = open.body.header;
        let start = header.location_offset();
        // (`header` holds the rest of the text from the `.subckt`)
        let len = Span::capped_len(&header.fragment()[..end - start]);
        SubcktBuilder {
            name: open.name,
            ports: open.ports,
            params: open.params,
            ast: self.ast,
            text: Span::new(start, start + len, header.location_line()),
        }
    }
}

/// Parses the file whose text is `i`. `blocks` holds its blocks. In a top
/// file (`top`), the parse stops at `.end` (golden `after_end`), and
/// `ASTBuilder::after_end` counts the lines after it. Other files read
/// past an `.end` line, and record it in `LocalAST::ignored_end` (HSPICE
/// ignores it with a warning, golden `end_in_include`).
///
/// At each include line, `include(file_name, section, pos)` starts the parse
/// of the included file and gives the cell of its result.
///
/// The open `.subckt` bodies are a list here, not calls on the stack, so
/// deep nesting does not use stack space; `MAX_NESTING` still limits the
/// depth (see `subckt::subckt_header`). Each body ends at its `.ends`. A
/// body that reaches the end of input (or `.end`) without `.ends` keeps the
/// rest of the input and records an error at its `.subckt`.
#[inline]
pub(super) fn parse_file_levels<'a>(
    blocks: &Blocks<'a>,
    mut i: LocatedSpan<'a>,
    top: bool,
    mut include: impl FnMut(&'a Path, Option<String>, Option<Pos>) -> IncludeResult,
) -> ASTBuilder {
    // `levels[0]` is the file level, the last one is the innermost body
    let mut levels = vec![Level::new(None)];
    // the number of `.alter` lines so far
    let mut alter = 0;
    loop {
        let level = levels.last_mut().expect("the file level");
        let body = level.open.as_ref().map(|open| open.body);
        // statement errors are recorded in `level.local.errors`
        let step;
        (i, step) = local_ast(i, body, blocks, &mut level.local);
        match step {
            Step::Open(open) => levels.push(Level::new(Some(open))),
            Step::Close { end } => {
                let subckt = levels.pop().expect("a body level").into_subckt(end);
                let parent = levels.last_mut().expect("the file level");
                parent.local.subckt.push(subckt);
            }
            Step::Include { file_name, section } => {
                level.flush();
                let pos = Pos::new(i);
                let res = include(file_name, section, pos);
                level.ast.segments.push(Segment::Include { res, pos });
            }
            Step::Alter { pos, stmt } => {
                level.flush();
                alter += 1;
                level.ast.segments.push(Segment::Alter {
                    index: alter,
                    pos,
                    stmt,
                });
            }
            Step::Cond { line, pos } => {
                level.flush();
                level.ast.segments.push(Segment::Cond { line, pos });
            }
            // HSPICE ignores `.end` in an included file, with a warning,
            // and reads on (golden `end_in_include`)
            Step::End { pos } if !top => {
                level.local.ignored_end.push(pos.map_or(0, |p| p.line_num))
            }
            Step::End { pos } => {
                let end = pos.map_or(i.location_offset(), |p| p.start);
                let after_end = AfterEnd {
                    line: pos.map_or(0, |p| p.line_num),
                    start: end,
                    lines: statement_lines(i.fragment()),
                };
                return finish(levels, Some(after_end), end);
            }
            Step::Eof => return finish(levels, None, i.location_offset()),
        }
    }
}

/// The AST of a file whose parse stopped at byte `end` with the open levels
/// `levels` (the file level first): the bodies with no `.ends` are closed,
/// each with an error at its `.subckt`, and their text ends at `end`.
fn finish(mut levels: Vec<Level<'_>>, after_end: Option<AfterEnd>, end: usize) -> ASTBuilder {
    // the innermost first
    while levels.len() > 1 {
        let mut level = levels.pop().expect("a body level");
        let body = level.open.as_ref().expect("a body level").body;
        level.local.errors.push(
            ParseErrorInner::MissingEnds {
                keyword: body.keyword,
                subckt: body.name.to_owned(),
            }
            .record(body.header),
        );
        let subckt = level.into_subckt(end);
        let parent = levels.last_mut().expect("the file level");
        parent.local.subckt.push(subckt);
    }
    let mut file = levels.pop().expect("the file level");
    file.flush();
    file.ast.after_end = after_end;
    file.ast
}
