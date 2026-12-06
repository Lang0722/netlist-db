//! M lines: 3 to 7 nodes, the model name, then values, `OFF` and
//! `key=value` parameters mixed in the order HSPICE reads them.
use super::super::tokens::{
    assigned_value, conditional_value, equal, group_value, loss_sep, mos_sep, name, span_text,
    trailing_delims,
};
use super::shared::{Arg, CtxResult, SpannedValue, no_continuation, spanned_value};
use super::split_model::{Split, split_model};
use crate::{
    ast::{KeyValueBuilder, ValueBuilder},
    err::ParseErrorInner,
    instance::{InstanceCtxBuilder, MOSFETBuilder, plain_word},
    span::{LocatedSpan, Span},
};
use nom::{
    IResult, Input as _, Parser, character::char, combinator::opt, multi::many1, sequence::preceded,
};

/// `Mxxx nd ng ns [nb [n5 [n6 [n7]]]] mname [l [w [ad [as [pd [ps [nrd
/// [nrs]]]]]]]] [OFF] params`: 3 to 7 nodes. Models with more than 4
/// terminals (BSIM-SOI: `d g s e p b t`) put the nodes after the 4th in
/// `extra_nodes`. See `split_model` for the model name. The numbers after
/// it are `l w ad as pd ps nrd nrs`, in that order (golden
/// `mos_positional`, `mos_positional_all`). HSPICE also runs a line with more
/// values (deck `q_positional_numbers_9`).
///
/// Values, `OFF` and `key=value` parameters can mix after the model name, and
/// each takes a place. `M1 d g 0 0 n w=2u 1u 3u` has W=1u: `w=2u` takes the place
/// of L and `1u` is at the place of W (decks `mx_*`). A place that a parameter
/// takes holds an empty value (see [`crate::instance::is_key_place`]). This keeps
/// the order of the line for its readers, which choose among the values of one
/// name. The parser cannot choose, because a word before the first parameter can
/// be a value (`M1 d g 0 0 a b w=2u 1u`, where `a` is the model).
///
/// `(`, `)` and `,` separate the values, also after `key=`: `w=(2u + 3u)` has W=2u,
/// and `w=(2u+3u)` has W=5u, because a space ends a word (decks `g*`). So a value can
/// start on a line and the next word can stand on a `+` line: `l=(1u` / `+ 2u)` has
/// L=1u and W=2u. A comma ends the value of a parameter (`l=1u,3u` has W=3u), but not
/// of `ic=` (decks `gx_*`, `hx_*`, `lt_*`). A lone `+` takes a place and gives no value
/// (see [`crate::instance::gives_no_value`]).
///
/// Only too few nodes are an error here. The parser does not know the models,
/// so in `M1 d g s b nch pl pw` it has `nch` and `pl` in the place of nodes.
/// The readers of the line, which know the models, count the nodes
/// (`models::MosLine`, the lowering of the query layer).
#[inline]
pub(super) fn mosfet(i: LocatedSpan<'_>) -> CtxResult<'_> {
    let start = i;
    let (i, mut tokens) = many1(preceded(mos_sep, name)).parse_complete(i)?;
    // (the last word is the first key when `=` comes after it)
    let i = match (loss_sep, char('=')).parse_complete(i) {
        Ok(_) => {
            let key = tokens.pop().expect("one word at least");
            start.take_from(key.start - start.location_offset())
        }
        Err(_) => i,
    };
    let Split {
        mut nodes,
        mname,
        mut positional,
    } = split_model(start, tokens, "a MOSFET", &[], 4)?;
    let mut params = Vec::new();
    let i = if no_continuation(i.fragment()) {
        i
    } else {
        mixed_args(start, i, &mut positional, &mut params)
    };
    if nodes.len() < 3 {
        return Err(ParseErrorInner::NodeCount {
            element: "a MOSFET",
            want: "3 to 7",
            found: nodes.len(),
        }
        .into());
    }
    let extra_nodes = if nodes.len() > 4 {
        nodes.split_off(4)
    } else {
        Vec::new()
    };
    Ok((
        i,
        InstanceCtxBuilder::MOSFET(MOSFETBuilder {
            nd: nodes[0],
            ng: nodes[1],
            ns: nodes[2],
            nb: nodes.get(3).copied(),
            extra_nodes,
            mname,
            positional,
            params,
        }),
    ))
}

/// A `key=value` of a MOSFET line: see [`mosfet`]
fn mos_key_value<'a>(
    src: LocatedSpan<'a>,
    i: LocatedSpan<'a>,
) -> IResult<LocatedSpan<'a>, KeyValueBuilder> {
    let (i, k) = name(i)?;
    let (i, v) = if span_text(src, k).eq_ignore_ascii_case("ic") {
        equal(assigned_value).parse_complete(i)?
    } else {
        equal(mos_value).parse_complete(i)?
    };
    Ok((i, KeyValueBuilder { k, v }))
}

/// The value after `key=` on a MOSFET line. `(` and `)` only separate words here, so
/// the value is the first word in them: `w=(2u + 3u)` is 2u, `w=(2u+3u)` is 5u. A
/// conditional value whose condition is in parentheses is one value:
/// `l=(a>b)?1u:2u` (see [`conditional_value`]), which the element line
/// then rejects, as HSPICE does (deck `ut2_m_names_paren`; the module doc
/// of `tokens::values`, "Element lines").
fn mos_value(i: LocatedSpan) -> IResult<LocatedSpan, ValueBuilder> {
    if !i.fragment().starts_with('(') {
        return group_value(i);
    }
    if let Ok(ok) = conditional_value(i) {
        return Ok(ok);
    }
    group_value(mos_sep(i)?.0)
}

/// One item after the model name of a MOSFET line. A word can be no value at all,
/// such as the `+` of `l=1u (2u + 3u)`, which HSPICE reads as AD.
fn mos_arg<'a>(src: LocatedSpan<'a>, i: LocatedSpan<'a>) -> IResult<LocatedSpan<'a>, Arg> {
    // (`mos_sep` stops at a `+` only when it is a word)
    if i.fragment().starts_with('+') {
        let (after, word) = i.take_split(1);
        let word: Span = word.into();
        return Ok((after, Arg::Pos((word, ValueBuilder::Expr(word)))));
    }
    if let Ok((after, kv)) = mos_key_value(src, i) {
        return Ok((after, Arg::Kv(kv)));
    }
    if let Ok((after, value)) = spanned_value(i) {
        return Ok((after, Arg::Pos(value)));
    }
    let (after, word) = name(i)?;
    Ok((after, Arg::Pos((word, ValueBuilder::Expr(word)))))
}

/// A value without quotes that reads as one number (see [`plain_word`]) becomes
/// that number.
fn read_plain_word(src: &LocatedSpan<'_>, v: &mut ValueBuilder) {
    if let ValueBuilder::Expr(sp) = *v
        && !src.fragment()[..sp.start - src.location_offset()].ends_with(['\'', '"'])
        && let Some(number) = plain_word(span_text(*src, sp))
    {
        *v = ValueBuilder::Num(number);
    }
}

/// The rest of a MOSFET line at `i`, after the values `positional` from the
/// words before the first parameter: see [`mosfet`]
fn mixed_args<'a>(
    start: LocatedSpan<'a>,
    i: LocatedSpan<'a>,
    positional: &mut Vec<SpannedValue>,
    params: &mut Vec<KeyValueBuilder>,
) -> LocatedSpan<'a> {
    let is_ic = |kv: &KeyValueBuilder| span_text(start, kv.k).eq_ignore_ascii_case("ic");
    let mut place = positional.len();
    // the values after `ic=` belong to it (decks `lt_ic_*`)
    let mut after_ic = false;
    let mut rest = mos_sep(i).map_or(i, |(j, ())| j);
    let mut end = i;
    while let Ok((after, item)) = mos_arg(start, rest) {
        match item {
            Arg::Kv(mut kv) => {
                after_ic = is_ic(&kv);
                read_plain_word(&start, &mut kv.v);
                params.push(kv);
                place += 1;
            }
            Arg::Pos(_) if after_ic => {}
            Arg::Pos((sp, mut value)) => {
                let hole: Span = rest.take(0).into();
                positional.resize(place, (hole, ValueBuilder::Expr(hole)));
                read_plain_word(&start, &mut value);
                positional.push((sp, value));
                place += 1;
            }
        }
        end = after;
        match mos_sep(after) {
            Ok((j, ())) => rest = j,
            Err(_) => break,
        }
    }
    opt(trailing_delims)
        .parse_complete(end)
        .map_or(end, |(j, _)| j)
}
