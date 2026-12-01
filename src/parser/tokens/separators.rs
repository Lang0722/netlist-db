//! The separators between words: spaces, `+` continuation lines (with the
//! comment and blank lines before them), and the `(`, `)` and `,` that some
//! lists also read as separators. Byte scans: they are on the path of every
//! word.
use super::super::lines::comment_space_newline;
use super::MyParser;
use super::past;
use crate::span::LocatedSpan;
use nom::{
    IResult, Input, Parser,
    branch::alt,
    bytes::complete::take_while1,
    character::char,
    combinator::{map, recognize},
    error::ErrorKind,
    multi::many0,
    sequence::preceded,
};

/// Spaces and tabs (and CR), not line breaks
#[inline]
pub(crate) fn space(i: LocatedSpan) -> IResult<LocatedSpan, LocatedSpan> {
    let s = i.fragment().as_bytes();
    let n = s
        .iter()
        .position(|c| !matches!(c, b'\t' | b'\r' | b' '))
        .unwrap_or(s.len());
    Ok((past(i, n), i.take(n)))
}
#[inline]
pub(in crate::parser) fn space1(i: LocatedSpan) -> IResult<LocatedSpan, LocatedSpan> {
    take_while1(|c: char| matches!(c, '\t' | '\r' | ' ')).parse_complete(i)
}

/// A line break inside a statement: the next line starts with `+`. (Lines that
/// end with `\` or `\\` were already joined when the file was read.)
#[inline]
fn continuation(i: LocatedSpan) -> IResult<LocatedSpan, ()> {
    if !may_continue(i.fragment()) {
        return Err(nom::Err::Error(nom::error::Error::new(i, ErrorKind::Char)));
    }
    map((comment_space_newline, char('+'), space), |_| ()).parse_complete(i)
}

/// Between the items of a line: a continuation (`+`) line, else spaces.
#[inline]
pub(in crate::parser) fn item_sep(i: LocatedSpan) -> IResult<LocatedSpan, ()> {
    alt((continuation, map(space1, |_| ()))).parse_complete(i)
}

/// A quick test, true whenever [`continuation`] may match at `s`: after the
/// spaces comes a `+` or a comment, or a line break and then a line that
/// starts with `+`, a comment, or is blank. (Most statements end with a line
/// break followed by the next statement: this avoids parsing it.)
#[inline]
fn may_continue(s: &str) -> bool {
    let s = s.trim_start_matches([' ', '\t', '\r']);
    match s.as_bytes().first() {
        Some(b'+' | b'*' | b'$') => true,
        Some(b'\n') => s[1..]
            .trim_start_matches([' ', '\t', '\r'])
            .starts_with(['+', '*', '$', '\n']),
        _ => false,
    }
}

#[inline]
pub(in crate::parser) fn multiline_sep<'a, T>(
    f: fn(LocatedSpan<'a>) -> IResult<LocatedSpan<'a>, T>,
) -> impl MyParser<'a, T> {
    alt((preceded(space1, f), preceded(continuation, f)))
}

/// Spaces, or a continuation (`+`) line with the comments and line breaks
/// before it
#[inline]
pub(in crate::parser) fn loss_sep(i: LocatedSpan) -> IResult<LocatedSpan, LocatedSpan> {
    let (j, s) = space(i)?;
    // (a continuation can only start with one of these, after the spaces)
    if j.fragment().starts_with(['\n', '$', '*', '+'])
        && let Ok(ok) = recognize(continuation).parse_complete(i)
    {
        return Ok(ok);
    }
    Ok((j, s))
}

/// Between the names of a node list: white space, a continuation line, or
/// `(`, `)` and `,`, which HSPICE also reads as delimiters:
/// `X1 (a b) sub`, `X2 a b sub (w=1 l=2)`, `E1 o 0 (p,n) 1`, `.SUBCKT (via) a b`.
pub(in crate::parser) fn node_sep(i: LocatedSpan) -> IResult<LocatedSpan, ()> {
    separator::<true, false>(i)
}

/// [`node_sep`] for the words of a MOSFET line. It stops at a `+` with no word right
/// after it, because such a `+` is a word there (decks `w*`): `1u + 2u`.
pub(in crate::parser) fn mos_sep(i: LocatedSpan) -> IResult<LocatedSpan, ()> {
    separator::<true, true>(i)
}

/// Between the items of a `.param` or `.option` statement: white space, a
/// continuation line, or `,`. HSPICE reads `.param a=1u,b=2u` (decks `pc_*`).
pub(in crate::parser) fn list_sep(i: LocatedSpan) -> IResult<LocatedSpan, ()> {
    separator::<false, false>(i)
}

/// The `,` that can end a `.param` or `.option` statement (decks `cc_*`)
pub(in crate::parser) fn trailing_commas(i: LocatedSpan) -> IResult<LocatedSpan, ()> {
    let (j, ()) = list_sep(i)?;
    if i.fragment()[..j.location_offset() - i.location_offset()].contains(',') {
        Ok((j, ()))
    } else {
        Err(nom::Err::Error(nom::error::Error::new(i, ErrorKind::Char)))
    }
}

#[inline]
fn separator<const PARENS: bool, const LONE_PLUS: bool>(
    i: LocatedSpan,
) -> IResult<LocatedSpan, ()> {
    let mut j = i;
    loop {
        let s = j.fragment().as_bytes();
        match s.first() {
            Some(b' ' | b'\t' | b'\r') => {
                let n = s
                    .iter()
                    .position(|b| !matches!(b, b' ' | b'\t' | b'\r'))
                    .unwrap_or(s.len());
                j = past(j, n);
            }
            Some(b',') => j = past(j, 1),
            Some(b'(' | b')') if PARENS => j = past(j, 1),
            Some(b'+')
                if LONE_PLUS
                    && s.get(1).is_none_or(|c| {
                        matches!(c, b' ' | b'\t' | b'\r' | b'\n' | b'(' | b')' | b',')
                    }) =>
            {
                break;
            }
            // (a continuation can only start with one of these)
            Some(b'\n' | b'$' | b'*' | b'+') => match continuation(j) {
                Ok((k, ())) => j = k,
                Err(_) => break,
            },
            _ => break,
        }
    }
    if j.location_offset() == i.location_offset() {
        Err(nom::Err::Error(nom::error::Error::new(i, ErrorKind::Space)))
    } else {
        Ok((j, ()))
    }
}

/// `)` closing a list of nodes in parentheses, as in `V1 (a 0) 1`; the white
/// space after it is left for the next separator
pub(in crate::parser) fn close_parens(i: LocatedSpan) -> IResult<LocatedSpan, ()> {
    if !i
        .fragment()
        .trim_start_matches([' ', '\t', '\r'])
        .starts_with(')')
    {
        return Err(nom::Err::Error(nom::error::Error::new(i, ErrorKind::Char)));
    }
    map((space, char(')'), many0((space, char(')')))), |_| ()).parse_complete(i)
}

/// `)` (or `,`) closing a node or parameter list, as in `X2 a b sub (w=1 l=2)`
pub(in crate::parser) fn trailing_delims(i: LocatedSpan) -> IResult<LocatedSpan, ()> {
    // (a quick test first: most lists end with a line break or a comment)
    let next = i.fragment().trim_start_matches([' ', '\t', '\r']);
    if !next.starts_with(['(', ')', ',', '\n', '+']) {
        return Err(nom::Err::Error(nom::error::Error::new(i, ErrorKind::Char)));
    }
    let (j, ()) = node_sep(i)?;
    let skipped = &i.fragment()[..j.location_offset() - i.location_offset()];
    if skipped.contains(['(', ')', ',']) {
        Ok((j, ()))
    } else {
        Err(nom::Err::Error(nom::error::Error::new(i, ErrorKind::Char)))
    }
}

/// The separator after the `=` of `key=value`: spaces, or, when only
/// spaces and a `$` comment follow on the line, the line end and the `+`
/// of the next `+` line (after blank lines and comment lines) with the
/// spaces after it. HSPICE reads `r1 1 0 r=` / `+ 5k` as `r=5k` (golden
/// `kw_value_next_line`).
#[inline]
pub(super) fn eq_sep(i: LocatedSpan) -> IResult<LocatedSpan, LocatedSpan> {
    let (rest, s) = space(i)?;
    if matches!(rest.fragment().as_bytes().first(), Some(b'\n' | b'$'))
        && let Ok(r) =
            map((comment_space_newline, char('+'), space), |(_, _, s)| s).parse_complete(rest)
    {
        return Ok(r);
    }
    Ok((rest, s))
}
