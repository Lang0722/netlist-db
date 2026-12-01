//! Single words: keys, names, file paths, quoted text, integers, and numbers
//! with their scale factor or unit, with the character classes they use.
use super::super::{file_text::is_raw_byte, lines::plus_line_after};
use super::past;
use crate::span::{LocatedSpan, Span};
use nom::{
    IResult, Input, Parser,
    branch::alt,
    bytes::complete::take_while1,
    character::{char, complete::digit1},
    combinator::{map, map_res},
    error::ErrorKind,
};

#[inline]
pub(in crate::parser) fn key(i: LocatedSpan) -> IResult<LocatedSpan, Span> {
    map(take_while1(is_key), |s: LocatedSpan| s.into()).parse_complete(i)
}

/// An HSPICE number with its scale factor or unit (`1m`, `1meg`, `10pF`,
/// `20db`). The rules are those of [`netlist_expr::scan_number`], the one
/// unit table of the repository (golden cases `units` and `units2`).
///
/// A plain number (digits, `.`, exponent) with no letter after it has no
/// unit, so `fast_float2` reads it: the same value, about 7 times faster
/// than `scan_number` for `8.1e-08`. Every other number goes to
/// `scan_number`.
#[inline]
pub(in crate::parser) fn float_unit(i: LocatedSpan) -> IResult<LocatedSpan, f64> {
    let s = i.fragment();
    let b = s.as_bytes();
    // `inf` and `nan` are names, not numbers
    let digit_first = match b.first() {
        Some(b'+' | b'-') => b.get(1),
        first => first,
    }
    .is_some_and(|&c| c.is_ascii_digit() || c == b'.');
    let number = if digit_first
        && let Ok((f, len)) = fast_float2::parse_partial::<f64, _>(s)
        && !b.get(len).is_some_and(u8::is_ascii_alphabetic)
    {
        Some((f, len))
    } else {
        netlist_expr::scan_number(s)
    };
    match number {
        // A number too large for `f64` (`1e999`) is not a number here: it is
        // kept as written, as an expression.
        Some((f, len)) if f.is_finite() => Ok((past(i, len), f)),
        _ => Err(nom::Err::Error(nom::error::Error::new(i, ErrorKind::Float))),
    }
}

/// The number (with its scale factor, as in `2.5u` or `1meg`) at the start of
/// `s`, and its length
pub(crate) fn number_prefix(s: &str) -> Option<(f64, usize)> {
    float_unit(crate::span::span(s, 0))
        .ok()
        .map(|(rest, v)| (v, s.len() - rest.fragment().len()))
}

/// Whether `s` is a list of numbers separated by commas, such as `0,0` in
/// `TC=0,0`; it is printed without quotes.
pub(crate) fn is_number_list(s: &str) -> bool {
    s.contains(',')
        && s.split(',').all(|item| {
            let i = crate::span::span(item, 0);
            float_unit(i).is_ok_and(|(rest, _)| rest.is_empty())
        })
}

#[inline]
pub(in crate::parser) fn key_str(i: LocatedSpan<'_>) -> IResult<LocatedSpan<'_>, (&str, Span)> {
    map(take_while1(is_key), |s: LocatedSpan| {
        let _s: &str = s.fragment();
        (_s, s.into())
    })
    .parse_complete(i)
}

/// A character of a file path without quotes: anything but white space
#[inline]
fn is_path(c: char) -> bool {
    !c.is_whitespace()
}

/// A character that stands for a byte that is not UTF-8 (see
/// `file_text::raw_byte`), or U+FFFD: it stays in its name, so the statement is
/// kept.
#[inline]
fn is_unread(c: char) -> bool {
    c == '\u{FFFD}' || is_raw_byte(c)
}

/// The ASCII letters and digits, and `others`: a table for each ASCII character
const fn ascii_set(others: &str) -> [bool; 128] {
    let mut set = [false; 128];
    let mut c = 0;
    while c < 128 {
        set[c] = (c as u8).is_ascii_alphanumeric();
        c += 1;
    }
    let others = others.as_bytes();
    let mut k = 0;
    while k < others.len() {
        set[others[k] as usize] = true;
        k += 1;
    }
    set
}

#[inline]
pub(in crate::parser) fn is_key(c: char) -> bool {
    c.is_alphanumeric() || c == '_'
}
/// `!` is in names such as `gnd!` (ground) and `vdd!` (golden `ground_alias`).
#[inline]
fn is_name(c: char) -> bool {
    // `<>` (bus bits) and `!` (global nets) are common in CDL netlists, `~`
    // (inverted signals) in netlists written by schematic editors
    static SET: [bool; 128] = ascii_set("/_.+-*^:@%#[]<>!|~");
    match SET.get(c as usize) {
        Some(&inside) => inside,
        None => c.is_alphanumeric() || is_unread(c),
    }
}

/// A name: [`is_name`] characters, but not starting with `*`, which starts an
/// inline comment (`cload out gnd 1000f *output loading`). A `$` is a character
/// of a name, but it starts a comment at the start of a word and after a word
/// that starts with a digit: `M$1`, `q$a`, and `1u$ note` (decks `cm_dollar_*`).
#[inline]
fn name_span(i: LocatedSpan) -> IResult<LocatedSpan, LocatedSpan> {
    let s = i.fragment();
    let dollar = !s.starts_with(|c: char| c.is_ascii_digit());
    let end = if s.starts_with(['*', '$']) {
        0
    } else {
        s.find(|c: char| !(is_name(c) || (dollar && c == '$')))
            .unwrap_or(s.len())
    };
    if end == 0 {
        return Err(nom::Err::Error(nom::error::Error::new(
            i,
            ErrorKind::TakeWhile1,
        )));
    }
    Ok((past(i, end), i.take(end)))
}
#[inline]
pub(super) fn is_formula(c: char) -> bool {
    static SET: [bool; 128] = ascii_set("/_.+-*^:");
    match SET.get(c as usize) {
        Some(&inside) => inside,
        None => c.is_alphanumeric() || is_unread(c),
    }
}

/// A file path in `'…'` or `"…"`: the text between the quotes.
#[inline]
fn quoted_path(i: LocatedSpan) -> IResult<LocatedSpan, LocatedSpan> {
    alt((|i| quoted(i, '\''), dquote)).parse_complete(i)
}

#[inline]
pub(in crate::parser) fn path(i: LocatedSpan) -> IResult<LocatedSpan, Span> {
    map(
        alt((quoted_path, take_while1(is_path))),
        |s: LocatedSpan| s.into(),
    )
    .parse_complete(i)
}

/// The text between the quote `q` at the start of `i` and the matching quote.
/// The text may go on over `+` continuation lines (with blank lines and comment
/// lines before them, which the reader of the text reports; a quote in such a
/// comment line is the matching quote, golden `elem_unquoted_cmtline`), but
/// not past the end of the statement: a quote that is not closed is an error,
/// instead of taking in the lines up to the next quote in the file.
pub(super) fn quoted(i: LocatedSpan, q: char) -> IResult<LocatedSpan, LocatedSpan> {
    let (j, _) = char(q).parse_complete(i)?;
    let s: &str = j.fragment();
    let mut from = 0;
    while let Some(off) = s[from..].find([q, '\n']) {
        let pos = from + off;
        if s[pos..].starts_with(q) {
            return Ok((j.take_from(pos + q.len_utf8()), j.take(pos)));
        }
        if plus_line_after(&s[pos..]).is_none() {
            break;
        }
        from = pos + 1;
    }
    Err(nom::Err::Error(nom::error::Error::new(i, ErrorKind::Char)))
}

/// `"text"`
#[inline]
pub(super) fn dquote(i: LocatedSpan) -> IResult<LocatedSpan, LocatedSpan> {
    quoted(i, '"')
}

#[inline]
pub(in crate::parser) fn integer(i: LocatedSpan) -> IResult<LocatedSpan, usize> {
    map_res(digit1, |s: LocatedSpan| s.parse()).parse_complete(i)
}

#[inline]
pub(in crate::parser) fn path_str(i: LocatedSpan<'_>) -> IResult<LocatedSpan<'_>, &str> {
    map(
        alt((quoted_path, take_while1(is_path))),
        |s: LocatedSpan| {
            let _s: &str = s.fragment();
            _s
        },
    )
    .parse_complete(i)
}

#[inline]
pub(in crate::parser) fn name_char(i: LocatedSpan) -> IResult<LocatedSpan, (u8, Span)> {
    map(name_span, |s: LocatedSpan| {
        (s.fragment().as_bytes()[0], s.into())
    })
    .parse_complete(i)
}

#[inline]
pub(in crate::parser) fn name(i: LocatedSpan) -> IResult<LocatedSpan, Span> {
    map(name_span, |s: LocatedSpan| s.into()).parse_complete(i)
}

#[inline]
pub(crate) fn name_str(i: LocatedSpan<'_>) -> IResult<LocatedSpan<'_>, (&str, Span)> {
    map(name_span, |s: LocatedSpan| {
        let _s: &str = s.fragment();
        (_s, s.into())
    })
    .parse_complete(i)
}
