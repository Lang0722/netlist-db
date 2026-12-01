//! Items made of several words: `key=value` parameters, `.param` items and
//! functions, `.option` items, `V(n)`/`I(n)` probes, and the nodes and
//! parameters of an element or `.subckt` line.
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

#[inline]
pub(in crate::parser) fn key_value(i: LocatedSpan) -> IResult<LocatedSpan, KeyValueBuilder> {
    let (i, (k, _, _, _)) = (name, loss_sep, char('='), eq_sep).parse_complete(i)?;
    let (i, v) = assigned_value(i)?;
    Ok((i, KeyValueBuilder { k, v }))
}

/// One assignment of a `.param` statement: `name=value`; a function
/// `name(a,b)='expr'` (the key is `name(a,b)`); or an optimization parameter
/// `name=OPTxxx(init, min, max)` (the value is `OPTxxx(init, min, max)`).
fn param_assignment(i: LocatedSpan) -> IResult<LocatedSpan, KeyValueBuilder> {
    let (mut i, mut k) = name(i)?;
    if i.fragment().starts_with('(')
        && let Some(len) = balanced_group(i.fragment())
    {
        k.len += len as u32;
        i = i.take_from(len);
    }
    let (i, _) = (loss_sep, char('='), eq_sep).parse_complete(i)?;
    let (mut rest, mut v) = assigned_value(i)?;
    if let ValueBuilder::Expr(e) = v
        && !i.fragment().starts_with(['\'', '"'])
    {
        let word = span_text(i, e);
        if word.starts_with(|c: char| c.is_ascii_alphabetic())
            && word.chars().all(|c| c.is_alphanumeric() || c == '_')
        {
            let (group, _) = space(rest)?;
            if group.fragment().starts_with('(')
                && let Some(len) = balanced_group(group.fragment())
            {
                rest = group.take_from(len);
                v = ValueBuilder::Expr(Span::new(
                    e.start,
                    rest.location_offset(),
                    e.line_num.get(),
                ));
            }
        }
    }
    Ok((rest, KeyValueBuilder { k, v }))
}

/// One item of a `.param` statement.
pub(in crate::parser) enum ParamItem {
    /// A function definition: `f(a,b)='a*b'`.
    Func(ParamFuncBuilder),
    /// `name=value`
    Value(KeyValueBuilder),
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

/// One item of a `.param` statement: `name=value`, or a function
/// definition `f(a,b)='a*b'`. In a function definition, spaces may stand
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
    alt((
        map(func, ParamItem::Func),
        map(param_assignment, ParamItem::Value),
    ))
    .parse_complete(i)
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
/// without the quotes.
#[inline]
pub(in crate::parser) fn option(
    i: LocatedSpan,
) -> IResult<LocatedSpan, (Span, Option<ValueBuilder>)> {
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
