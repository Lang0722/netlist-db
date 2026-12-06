//! Items made of several words: `key=value` parameters, `.param` items and
//! functions, `.option` items, `V(n)`/`I(n)` probes, and the nodes and
//! parameters of an element or `.subckt` line.
//!
//! A `.param` item can have no value: a name alone (`a` of `.param a
//! b=1`), or a name and `=` with nothing after it, or with the next item
//! after it (`a` of `.param a= b=1`: a word that an `=` follows is a key).
//! It is [`ParamItem::NoValue`]: the statement skips the item with a
//! warning and reads the other items (see [`param_assignment`]). A name
//! after a `+` in the middle of a line is not one (`.param x = a + b` is
//! arithmetic with spaces, an error as before: the `.param` statement
//! decides, where it reads the separator). HSPICE rejects every such
//! item with a syntax error, and it stops on `.param x = a + b` too (decks
//! `pn_*` in `scripts/hspice_kit/param_no_value/`). Reading on is the
//! owner's choice, and the warning says that HSPICE rejects the deck
//! (`golden/NOTES.md`, "Differences that stay: HSPICE stops and
//! netlist-db reads a value"). On element, `X` and
//! `.subckt` lines and in `.option`, a `key=` with no value is not read
//! this way: the statement fails there.
use super::separators::{eq_sep, loss_sep, node_sep, space, trailing_delims};
use super::values::{assigned_formula, assigned_value, balanced_group, formula, unquote, value};
use super::words::{dquote, key, name, name_str};
use super::{MyParser, span_text};
use crate::{
    ast::{KeyValueBuilder, ParamFuncBuilder, TokenBuilder, ValueBuilder},
    span::{LocatedSpan, Span},
};
use nom::{
    IResult, Input, Parser,
    branch::alt,
    character::char,
    combinator::{map, opt},
    error::ErrorKind,
    multi::{many1, separated_list0},
    sequence::{delimited, preceded},
};

/// `=` and the value of `f` after it. The `=` and the value can be on the next
/// `+` line (see [`eq_sep`], deck `m_eq_split`).
#[inline]
pub(in crate::parser) fn equal<'a, T, F: MyParser<'a, T>>(f: F) -> impl MyParser<'a, T> {
    map((loss_sep, char('='), eq_sep, f), |(_, _, _, v)| v)
}

/// Fails when `i` starts with `<` or `>`: no key starts so. After a value
/// and a space, the text is a comparison (`.param z = c >= d`), which
/// HSPICE rejects there (decks `ut2_ge_space`, `ut3_le_space`; the module
/// doc of `values`). So the items end before it, and the statement fails
/// on it.
fn not_comparison(i: LocatedSpan) -> IResult<LocatedSpan, ()> {
    if i.fragment().starts_with(['<', '>']) {
        return Err(nom::Err::Error(nom::error::Error::new(
            i,
            ErrorKind::Verify,
        )));
    }
    Ok((i, ()))
}

#[inline]
pub(in crate::parser) fn key_value(i: LocatedSpan) -> IResult<LocatedSpan, KeyValueBuilder> {
    let (i, ()) = not_comparison(i)?;
    let (i, (k, _, _, _)) = (name, loss_sep, char('='), eq_sep).parse_complete(i)?;
    let (i, v) = assigned_value(i)?;
    Ok((i, KeyValueBuilder { k, v }))
}

/// The key of a `.param` item, as [`param_assignment`] reads it
#[derive(Debug, Clone, Copy)]
enum ParamKey {
    /// A name that a parameter can have: it starts with a letter or `_`.
    Name(Span),
    /// Another key: a name that starts otherwise (`5`, which is a key only
    /// before a `=`: `.param 5=1`), or a name with a group in parentheses
    /// right after it (`f(x)`, a malformed function, or `v(a)`).
    Other(Span),
}

impl ParamKey {
    /// The name at the start of `i`, with the group in parentheses right
    /// after it, when the group closes on its line. A word that starts
    /// with `<` or `>` is no key (see [`not_comparison`]).
    fn read(i: LocatedSpan) -> IResult<LocatedSpan, Self> {
        let (i, ()) = not_comparison(i)?;
        let (rest, mut k) = name(i)?;
        if rest.fragment().starts_with('(')
            && let Some(len) = balanced_group(rest.fragment())
        {
            k.len += len as u32;
            return Ok((rest.take_from(len), Self::Other(k)));
        }
        let named = span_text(i, k).starts_with(|c: char| c.is_alphabetic() || c == '_');
        Ok((rest, if named { Self::Name(k) } else { Self::Other(k) }))
    }

    fn span(self) -> Span {
        match self {
            Self::Name(k) | Self::Other(k) => k,
        }
    }
}

/// One assignment of a `.param` statement: `name=value`; a function
/// `name(a,b)='expr'` (the key is `name(a,b)`); or an optimization parameter
/// `name=OPTxxx(init, min, max)` (the value is `OPTxxx(init, min, max)`).
///
/// A name with no value is [`ParamItem::NoValue`]: a name alone (`a` of
/// `.param a b=1`), or a name and `=` with no value after it, at the end of
/// the statement or before the next item (`a` of `.param a= b=1`, see
/// [`param_value`]). The item ends after the name, or after the `=`, so the
/// statement goes on with the next item. Only a [`ParamKey::Name`] can have
/// no value: another key with no value fails (`.param 5`, `.param f(x)=`).
fn param_assignment(i: LocatedSpan) -> IResult<LocatedSpan, ParamItem> {
    let (after_key, key) = ParamKey::read(i)?;
    let k = key.span();
    let (after_eq, _) = match (loss_sep, char('=')).parse_complete(after_key) {
        Ok(ok) => ok,
        Err(e) => return no_value(key, after_key).ok_or(e),
    };
    let (at_value, _) = eq_sep(after_eq)?;
    match param_value(at_value) {
        Some((rest, v)) => Ok((rest, ParamItem::Value(KeyValueBuilder { k, v }))),
        None => no_value(key, after_eq)
            .ok_or_else(|| nom::Err::Error(nom::error::Error::new(at_value, ErrorKind::Verify))),
    }
}

/// The item of `key` when it has no value: the input goes on at `rest`.
/// `None` for a key that is not a [`ParamKey::Name`].
fn no_value(key: ParamKey, rest: LocatedSpan) -> Option<(LocatedSpan, ParamItem)> {
    match key {
        ParamKey::Name(k) => Some((rest, ParamItem::NoValue(k))),
        ParamKey::Other(_) => None,
    }
}

/// The value after the `=` of a `.param` item (see [`param_assignment`]),
/// or `None` when the item has none: no value reads at `i` (the end of the
/// statement, a comment, a text that is not a value), or the word that
/// reads there is the key of the next item, because a lone `=` follows it
/// (`b` of `.param a= b=1`, also with spaces around the `=` or with the `=`
/// on a `+` line, as a key reads). A word that the value reads with
/// operators is not a key: in `.param a=b>=c` the value is `b>=c`.
fn param_value(i: LocatedSpan) -> Option<(LocatedSpan, ValueBuilder)> {
    let (rest, v) = assigned_value(i).ok()?;
    if starts_next_item(i, rest) {
        return None;
    }
    Some(call_after_space(i, rest, v))
}

/// The value `v` read from `start` to `rest`, with the group in
/// parentheses after it when the value is one word and only spaces stand
/// between: the word and the group are one call (`OPTxxx (init, min,
/// max)`).
fn call_after_space<'a>(
    start: LocatedSpan<'a>,
    rest: LocatedSpan<'a>,
    v: ValueBuilder,
) -> (LocatedSpan<'a>, ValueBuilder) {
    if let ValueBuilder::Expr(e) = v
        && !start.fragment().starts_with(['\'', '"'])
    {
        let word = span_text(start, e);
        if word.starts_with(|c: char| c.is_ascii_alphabetic())
            && word.chars().all(|c| c.is_alphanumeric() || c == '_')
            && let Ok((group, _)) = space(rest)
            && group.fragment().starts_with('(')
            && let Some(len) = balanced_group(group.fragment())
        {
            let rest = group.take_from(len);
            let call = Span::new(e.start, rest.location_offset(), e.line_num.get());
            return (rest, ValueBuilder::Expr(call));
        }
    }
    (rest, v)
}

/// Whether the value read from `start` to `rest` is the key of the next
/// `.param` item: it is one name, and a lone `=` follows it (after
/// spaces, or on a `+` line).
fn starts_next_item(start: LocatedSpan, rest: LocatedSpan) -> bool {
    // (the test of the `=` first: a value that no `=` follows pays only it)
    let lone_eq = loss_sep(rest).is_ok_and(|(j, _)| {
        let s: &str = j.fragment();
        s.starts_with('=') && !s.starts_with("==")
    });
    lone_eq && name(start).is_ok_and(|(end, _)| end.location_offset() == rest.location_offset())
}

/// One item of a `.param` statement.
pub(in crate::parser) enum ParamItem {
    /// A function definition: `f(a,b)='a*b'`.
    Func(ParamFuncBuilder),
    /// `name=value`
    Value(KeyValueBuilder),
    /// A name with no value (see [`param_assignment`]): the parameter is
    /// not defined, and the statement warns
    /// ([`crate::err::ParseErrorInner::ParamNoValue`]).
    NoValue(Span),
}

/// The body of a function without quotes: [`formula`], which reads a group
/// that goes on on a `+` line, or else [`assigned_formula`], which reads a group
/// with spaces.
fn func_body(i: LocatedSpan) -> IResult<LocatedSpan, Span> {
    match formula(i) {
        Ok((rest, body)) if !rest.fragment().starts_with('(') => Ok((rest, body)),
        _ => assigned_formula(i),
    }
}

/// One item of a `.param` statement: `name=value`, a name with no value
/// (see [`param_assignment`]), or a function definition `f(a,b)='a*b'`.
/// In a function definition, spaces may stand
/// around the arguments and around `=`, not between the name and `(`, the
/// argument list can go on on a `+` line (HSPICE accepts `.param g(x,` /
/// `+ y)='x+y'`: golden `func_args_plus`), and the body is the text of the
/// expression, without its quotes.
#[inline]
pub(in crate::parser) fn param_item(i: LocatedSpan) -> IResult<LocatedSpan, ParamItem> {
    fn func(i: LocatedSpan) -> IResult<LocatedSpan, ParamFuncBuilder> {
        let (i, name) = name(i)?;
        map(
            (
                char('('),
                separated_list0(char(','), delimited(loss_sep, key, loss_sep)),
                char(')'),
                equal(alt((unquote, func_body))),
            ),
            |(_, args, _, body)| ParamFuncBuilder { name, args, body },
        )
        .parse_complete(i)
    }
    alt((map(func, ParamItem::Func), param_assignment)).parse_complete(i)
}

/// `key_value` that also gives the key's text.
#[inline]
pub(in crate::parser) fn key_value_str<'a>(
    i: LocatedSpan<'a>,
) -> IResult<LocatedSpan<'a>, (&'a str, KeyValueBuilder)> {
    map((name_str, equal(assigned_value)), |((s, k), v)| {
        (s, KeyValueBuilder { k, v })
    })
    .parse_complete(i)
}

#[inline]
pub(in crate::parser) fn token(input: LocatedSpan) -> IResult<LocatedSpan, TokenBuilder> {
    alt((
        map(key_value, TokenBuilder::KV),
        map(v, TokenBuilder::V),
        map(i, TokenBuilder::I),
        map(value, TokenBuilder::Value),
    ))
    .parse_complete(input)
}

/// One `.option` item: `name`, `name=value`, or `name="string"`
/// (`sim_dspf="<scope> <file>"`). A string is kept as an `Expr` span
/// without the quotes. An item does not start with an operator of a
/// conditional value (`<`, `>`, `!`, `|`, `:`), so `.option x = a > b`
/// fails on `> b`, as a `.param` line does (the module doc of `values`, "A
/// space before an operator"; `.option` was not probed).
#[inline]
pub(in crate::parser) fn option(
    i: LocatedSpan,
) -> IResult<LocatedSpan, (Span, Option<ValueBuilder>)> {
    if i.fragment().starts_with(['<', '>', '!', '|', ':']) {
        return Err(nom::Err::Error(nom::error::Error::new(
            i,
            ErrorKind::Verify,
        )));
    }
    alt((
        map((name, equal(dquote)), |(k, s)| {
            (k, Some(ValueBuilder::Expr(s.into())))
        }),
        map(key_value, |kv| (kv.k, Some(kv.v))),
        map(name, |k| (k, None)),
    ))
    .parse_complete(i)
}
/// `V(name)` or `I(name)`: `letter` (lower case) in either case, then the
/// name in parentheses. Gives the name.
#[inline]
fn probe_node(i: LocatedSpan, letter: char) -> IResult<LocatedSpan, Span> {
    map(
        (
            alt((char(letter.to_ascii_uppercase()), char(letter))),
            loss_sep,
            char('('),
            loss_sep,
            name,
            loss_sep,
            char(')'),
        ),
        |(_, _, _, _, name, _, _)| name,
    )
    .parse_complete(i)
}
/// `V(name)` in either case
#[inline]
pub(in crate::parser) fn v(i: LocatedSpan) -> IResult<LocatedSpan, Span> {
    probe_node(i, 'v')
}
/// `I(name)` in either case
#[inline]
fn i(i: LocatedSpan) -> IResult<LocatedSpan, Span> {
    probe_node(i, 'i')
}

fn many0_dummyfirst<'a, T, F>(
    mut f: F,
) -> impl FnMut(LocatedSpan<'a>) -> IResult<LocatedSpan<'a>, Vec<T>>
where
    F: MyParser<'a, T>,
    T: Default,
{
    move |mut i: LocatedSpan| {
        let mut acc = Vec::with_capacity(4);
        acc.push(T::default());
        loop {
            let len = i.input_len();
            match f.parse_complete(i) {
                Err(nom::Err::Error(_)) => return Ok((i, acc)),
                Err(e) => return Err(e),
                Ok((i1, o)) => {
                    // infinite loop check: the parser must always consume
                    if i1.input_len() == len {
                        return Err(nom::Err::Error(nom::error::Error::new(i, ErrorKind::Many0)));
                    }

                    i = i1;
                    acc.push(o);
                }
            }
        }
    }
}

/// The nodes (ports) and `key=value` parameters of an element or `.subckt`
/// line: names up to the first one that has `=` after it, which is the key
/// of the first parameter.
#[inline]
pub(in crate::parser) fn ports_params(
    i: LocatedSpan,
) -> IResult<LocatedSpan, (Vec<Span>, Vec<KeyValueBuilder>)> {
    map(
        (
            many1(preceded(node_sep, name)),
            opt((
                equal(assigned_value),
                many0_dummyfirst(preceded(node_sep, key_value)),
            )),
            opt(trailing_delims),
        ),
        |(mut ports, _params, _)| match _params {
            Some((first_value, mut params)) => {
                let first_key = ports.pop().unwrap();
                params[0] = KeyValueBuilder {
                    k: first_key,
                    v: first_value,
                };
                (ports, params)
            }
            None => (ports, Vec::new()),
        },
    )
    .parse_complete(i)
}
