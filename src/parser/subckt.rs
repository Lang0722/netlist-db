//! `.subckt` (and `.macro`) headers, the body that a statement is in, and the
//! limit on how deep bodies nest.
use nom::{Parser, combinator::opt};

use super::lines::statement_end;
use super::tokens::{name_str, node_sep, ports_params};
use crate::{
    ast::KeyValueBuilder,
    err::{Failure, ParseErrorInner},
    span::{LocatedSpan, Span},
};

/// The deepest `.subckt` nesting that is parsed: a definition at file
/// level is level 1. A deeper `.subckt` is one `NestingTooDeep` error, and
/// its definition is skipped. The parser keeps the open bodies in a list,
/// not on the call stack, but the builders nest one level for each body,
/// and the code that walks them recurses.
///
/// The parser counts the levels in each file. An `.include` inside a body
/// puts the included file in that body (golden `include_in_subckt`), so a
/// chain of includes can nest deeper: a walker that follows
/// `Segment::Include` must count the levels across includes and stop at
/// this limit, as `Files::build` does.
pub const MAX_NESTING: usize = 256;

/// The `.subckt` body that a statement is in.
#[derive(Debug, Clone, Copy)]
pub(super) struct Body<'a> {
    /// The start of the `.subckt` statement (the `.` of `.subckt`).
    pub(super) header: LocatedSpan<'a>,
    /// The subckt name, as written.
    pub(super) name: &'a str,
    /// `subckt` or `macro`: the keyword of the header.
    pub(super) keyword: &'static str,
    /// The number of open `.subckt` bodies, this one included
    /// (1 for a definition at file level).
    pub(super) depth: usize,
}

/// A `.subckt` (or `.macro`) header whose body is being parsed.
pub(super) struct Open<'a> {
    pub(super) body: Body<'a>,
    pub(super) name: Span,
    pub(super) ports: Vec<Span>,
    pub(super) params: Vec<KeyValueBuilder>,
}

/// Parses the header of a `.subckt` (or `.macro`) statement after its
/// keyword. `header` is the start of the statement (the `.` of `.subckt`),
/// `keyword` is `subckt` or `macro`, and `parent` is the body that the
/// statement is in. Fails when the header fails, or when the definition is
/// nested deeper than `MAX_NESTING` levels.
#[inline]
pub(super) fn subckt_header<'a>(
    i: LocatedSpan<'a>,
    header: LocatedSpan<'a>,
    keyword: &'static str,
    parent: Option<Body<'a>>,
) -> Result<(LocatedSpan<'a>, Open<'a>), Failure> {
    let (i, (_, (name_str, name), ports_params)) =
        (node_sep, name_str, opt(ports_params)).parse_complete(i)?;
    let (ports, params) = ports_params.unwrap_or_default();
    // The header must use its whole logical line: text that is left over
    // would otherwise change the ports or become part of the body.
    let i = statement_end(i)?;
    let depth = parent.map_or(1, |p| p.depth + 1);
    if depth > MAX_NESTING {
        return Err(ParseErrorInner::NestingTooDeep {
            keyword,
            subckt: name_str.to_owned(),
            limit: MAX_NESTING,
        }
        .into());
    }
    let body = Body {
        header,
        name: name_str,
        keyword,
        depth,
    };
    Ok((
        i,
        Open {
            body,
            name,
            ports,
            params,
        },
    ))
}
