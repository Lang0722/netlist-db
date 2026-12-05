//! The pieces that several element families read the same way: values with
//! their text, positional and `key=value` arguments, the two leading nodes,
//! the quick end-of-statement scan, and the errors they share.
use super::super::{
    lines::statement_end,
    tokens::{close_parens, group_value, key_value, multiline_sep, name, node_sep, value},
};
use crate::{
    ast::{KeyValueBuilder, ValueBuilder},
    err::{Failure, ParseErrorInner},
    instance::InstanceCtxBuilder,
    span::{LocatedSpan, Span},
};
use nom::{
    IResult, Input as _, Parser,
    branch::alt,
    combinator::{map, opt},
    error::{Error, ErrorKind},
    multi::many0,
    sequence::preceded,
};

/// The rest of the input and the element after its name, or why the line
/// is not that element.
pub(super) type CtxResult<'a> = Result<(LocatedSpan<'a>, InstanceCtxBuilder), Failure>;

/// A token with its text
pub(super) type SpannedValue = (Span, ValueBuilder);

#[inline]
pub(super) fn fail<T>(i: LocatedSpan, kind: ErrorKind) -> IResult<LocatedSpan, T> {
    Err(nom::Err::Error(Error::new(i, kind)))
}

/// The two nodes after the name of an R, C, L, V or I line. The nodes may
/// be in parentheses: `R1 (a b) 1k`.
#[inline]
pub(super) fn two_nodes(i: LocatedSpan) -> IResult<LocatedSpan, (Span, Span)> {
    let (i, (n1, n2, _)) = (
        preceded(node_sep, name),
        preceded(node_sep, name),
        opt(close_parens),
    )
        .parse_complete(i)?;
    Ok((i, (n1, n2)))
}

/// A value with its text as written (a quoted expression with its
/// quotes). A token that starts with `*` is not one: ` *` starts a
/// comment.
#[inline]
pub(super) fn spanned_value(i: LocatedSpan) -> IResult<LocatedSpan, SpannedValue> {
    spanned(i, value)
}

/// [`group_value`] with its text: the value after the `=` of `key=value` on a
/// V or I line, where a comma ends the value (`AC=1,90`).
#[inline]
pub(super) fn spanned_group_value(i: LocatedSpan) -> IResult<LocatedSpan, SpannedValue> {
    spanned(i, group_value)
}

#[inline]
fn spanned<'a>(
    i: LocatedSpan<'a>,
    parse: fn(LocatedSpan<'a>) -> IResult<LocatedSpan<'a>, ValueBuilder>,
) -> IResult<LocatedSpan<'a>, SpannedValue> {
    if i.fragment().starts_with('*') {
        return Err(nom::Err::Error(nom::error::Error::new(i, ErrorKind::Char)));
    }
    let (rest, v) = parse(i)?;
    let len = rest.location_offset() - i.location_offset();
    Ok((rest, (i.take(len).into(), v)))
}

/// A positional value or a `key=value` parameter
pub(super) enum Arg {
    Pos(SpannedValue),
    Kv(KeyValueBuilder),
}

#[inline]
fn arg(i: LocatedSpan) -> IResult<LocatedSpan, Arg> {
    alt((map(key_value, Arg::Kv), map(spanned_value, Arg::Pos))).parse_complete(i)
}

/// Values after the model name and `key=value` parameters
type Args = (Vec<SpannedValue>, Vec<KeyValueBuilder>);

/// Positional values and `key=value` parameters, in any order
#[inline]
pub(super) fn args(i: LocatedSpan) -> IResult<LocatedSpan, Args> {
    map(many0(multiline_sep(arg)), |args| {
        let mut positional = Vec::new();
        let mut params = Vec::new();
        for arg in args {
            match arg {
                Arg::Pos(v) => positional.push(v),
                Arg::Kv(kv) => params.push(kv),
            }
        }
        (positional, params)
    })
    .parse_complete(i)
}

/// The error of an R, C, L, V or I line with no value and no parameters,
/// where `i` is after its nodes: `R1 a b`, or a token that is not a value
/// (`R1 a b {x}`), which the error is about.
#[cold]
pub(super) fn no_value(i: LocatedSpan, element: &'static str, key: &'static str) -> Failure {
    if statement_end(i).is_ok() {
        ParseErrorInner::NoValue { element, key }.into()
    } else {
        Failure::at(ParseErrorInner::BadValue { element }, i)
    }
}

/// True when the statement cannot go on after `s`: only spaces and a `$`
/// comment follow on this line, and the next line does not start (after
/// spaces) with `+`, `*`, `$` or an empty line, which a `+` line may
/// follow. `+` lines with only spaces and a comment (`+ $Y=0.2`, as
/// extraction tools write) may come first, each ended by a newline or by
/// the end of the input. A
/// quick test that gives the same result as parsing the rest of the
/// statement (`multiline_sep`, `comment_space_newline`). `false` when it
/// cannot tell.
#[inline]
pub(super) fn no_continuation(s: &str) -> bool {
    let b = s.as_bytes();
    let skip_space = |mut j: usize| {
        while b.get(j).is_some_and(|c| matches!(c, b' ' | b'\t' | b'\r')) {
            j += 1;
        }
        j
    };
    // a comment up to the end of the line
    let skip_comment = |j: usize| {
        j + b[j..]
            .iter()
            .position(|&c| c == b'\n')
            .unwrap_or(b.len() - j)
    };
    let mut j = skip_space(0);
    if b.get(j) == Some(&b'$') {
        j = skip_comment(j);
    }
    match b.get(j) {
        None => return true,
        Some(b'\n') => {}
        Some(_) => return false,
    }
    let mut k = skip_space(j + 1);
    while b.get(k) == Some(&b'+') {
        k = skip_space(k + 1);
        if matches!(b.get(k), Some(b'$' | b'*')) {
            k = skip_comment(k);
        }
        match b.get(k) {
            // the input ends after a comment-only `+` line
            None => return true,
            Some(b'\n') => {}
            Some(_) => return false,
        }
        k = skip_space(k + 1);
    }
    !matches!(b.get(k), Some(b'*' | b'$' | b'\n'))
}
