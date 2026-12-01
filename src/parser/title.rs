//! The title line: how line 1 of a top file is read, in each [`TitleLine`]
//! mode.
use nom::Input as _;

use super::TitleLine;
use super::command_names::canonical_cmd;
use super::instance::instance;
use super::lines::{skip_comment_lines, skip_statement, statement_end};
use super::tokens::{raw_span, space};
use crate::{
    ast::ValueBuilder,
    err::{ParseError, ParseErrorInner},
    instance::InstanceCtxBuilder,
    parse_tree::TitleLineInfo,
    span::{LocatedSpan, Span},
};

/// What line 1 of a file gave
pub(super) struct Title<'a> {
    /// The input after the title line: the whole input when line 1 is parsed
    pub(super) rest: LocatedSpan<'a>,
    /// What `TitleLine::Auto` or `TitleLine::Yes` did with line 1 (for
    /// `ASTBuilder::title`)
    pub(super) info: Option<TitleLineInfo>,
    /// The title that `TitleLine::NotDot` read (for `LocalAST::title`)
    pub(super) text: Option<Span>,
    /// `PlusAfterTitle` (`Auto`, `Yes`) or `TitleIsElement` (`NotDot`)
    pub(super) error: Option<ParseError>,
}

/// Reads line 1 of the text `i` (at its start) as `mode` says. An included
/// file and a `.lib` section have no title line: their mode is
/// `TitleLine::No`.
pub(super) fn read_title(i: LocatedSpan<'_>, mode: TitleLine) -> Title<'_> {
    let mut title = Title {
        rest: i,
        info: None,
        text: None,
        error: None,
    };
    match mode {
        TitleLine::No => {}
        TitleLine::NotDot => {
            if let Some((rest, text, element)) = title_statement(i) {
                if element {
                    title.error = Some(ParseErrorInner::TitleIsElement.record(i));
                }
                title.text = Some(text);
                title.rest = rest;
            }
        }
        TitleLine::Auto | TitleLine::Yes => {
            let text: &str = i.fragment();
            title.info = title_mode_line(text, mode);
            if title.info.as_ref().is_some_and(|t| t.skipped) {
                // start at line 2
                let mut rest = i.take_from(text.find('\n').map_or(text.len(), |n| n + 1));
                // A `+` line right after the title line: HSPICE rejects the
                // deck (golden `title_plus`), also after `*` comment lines
                // (golden `title_plus_gap`). It is one error, and its lines
                // are skipped.
                let next = skip_comment_lines(rest);
                if next.fragment().starts_with('+') {
                    title.error = Some(ParseErrorInner::PlusAfterTitle.record(next));
                    rest = skip_statement(next);
                }
                title.rest = rest;
            }
        }
    }
    title
}

/// The dot commands after which a top file is a library loaded directly,
/// when they start line 1 (`TitleLine::Auto`).
const LIBRARY_CMDS: [&str; 8] = [
    "subckt", "macro", "lib", "inc", "include", "model", "prot", "protect",
];

/// What `mode` does with line 1 of the top file `text`, or `None` when
/// line 1 has no text or `mode` is `TitleLine::No` or `TitleLine::NotDot`
/// (see [`title_statement`]).
fn title_mode_line(text: &str, mode: TitleLine) -> Option<TitleLineInfo> {
    let line = text.split('\n').next().unwrap_or_default();
    let line = line.strip_suffix('\r').unwrap_or(line);
    if line.trim().is_empty() {
        return None;
    }
    let (skipped, message) = match mode {
        TitleLine::No | TitleLine::NotDot => return None,
        TitleLine::Yes => (
            true,
            "line 1 is the title line (title_line = yes), so it is not parsed".to_owned(),
        ),
        TitleLine::Auto => {
            let cmd = line
                .trim_start_matches([' ', '\t'])
                .strip_prefix('.')
                .map(|s| {
                    let end = s
                        .find(|c: char| !(c.is_alphanumeric() || c == '_'))
                        .unwrap_or(s.len());
                    s[..end].to_ascii_lowercase()
                })
                .filter(|cmd| LIBRARY_CMDS.contains(&canonical_cmd(cmd)));
            match cmd {
                Some(cmd) => (
                    false,
                    format!(
                        "line 1 starts with `.{cmd}`, so the file is read as a library and line 1 is parsed"
                    ),
                ),
                None => (
                    true,
                    "line 1 is the title line (HSPICE ignores line 1 of the top file), so it is not parsed"
                        .to_owned(),
                ),
            }
        }
    };
    Some(TitleLineInfo {
        line: Span::new(0, line.len(), 1),
        skipped,
        message,
    })
}

/// HSPICE reads the first line of the input netlist as its title. The first
/// line of a top-level file (with its `+` continuation lines) is its title,
/// unless it is blank, a comment or a dot-command. Returns the input after
/// the title, the title, and whether that line is also a well-formed element
/// (which HSPICE ignores as well; worth a warning).
fn title_statement(i: LocatedSpan) -> Option<(LocatedSpan, Span, bool)> {
    let text: &str = i.fragment();
    let line = text[..text.find('\n').unwrap_or(text.len())].trim();
    if line.is_empty() || line.starts_with(['*', '$', '.', '+']) {
        return None;
    }
    let rest = skip_statement(i);
    let (start, _) = space(i).ok()?;
    let element = line.starts_with(|c: char| "RCLVIMQDXEFGHKrclvimqdxefghk".contains(c))
        && instance(start).is_ok_and(|(end, inst)| {
            // (a title of plain words can read as a MOSFET whose L and W are
            // names of parameters: `mux 2 pra 1 com transmission gate`)
            let words = matches!(&inst.ctx, InstanceCtxBuilder::MOSFET(m)
                if !m.extra_nodes.is_empty()
                    || m.positional.iter().any(|(_, v)| matches!(v, ValueBuilder::Expr(_))));
            !words
                && statement_end(end)
                    .is_ok_and(|next| next.location_offset() >= rest.location_offset())
        });
    Some((rest, raw_span(i, rest), element))
}
