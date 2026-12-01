//! E, F, G and H lines: the controlled sources, linear, `POLY(n)`,
//! piecewise-linear (`PWL(n)`, `AND(n)`, …) and behavioral (`VOL=`,
//! `CUR=`), and the check for the forms that are not parsed.
use super::super::tokens::{
    integer, item_sep, key_str, key_value, loss_sep, multiline_sep, name, name_char, node_sep,
    trailing_delims, value,
};
use super::shared::fail;
use crate::{
    ast::{KeyValueBuilder, ValueBuilder},
    instance::{ControlledKind, ControlledPwlBuilder, ControlledSourceBuilder, InstanceCtxBuilder},
    span::{LocatedSpan, Span},
};
use nom::{
    IResult, Parser,
    character::char,
    combinator::{map_res, opt},
    error::{Error, ErrorKind},
    multi::{count, many0},
    sequence::preceded,
};

const CONTROLLED_KEYWORDS: [&str; 6] = ["VCVS", "VCCS", "CCCS", "CCVS", "VCR", "VCCAP"];
/// Controlled-source forms that are not parsed yet: they are reported
/// instead of being misread as nodes
const UNSUPPORTED_CONTROLLED: [&str; 6] =
    ["DELAY", "LAPLACE", "POLE", "FREQ", "OPAMP", "TRANSFORMER"];
/// Piecewise-linear transfer functions of controlled sources
const PWL_FUNCTIONS: [&str; 7] = ["PWL", "NPWL", "PPWL", "AND", "NAND", "OR", "NOR"];

/// The optional `VCVS`/`VCCS`/... keyword
#[inline]
fn controlled_keyword(i: LocatedSpan) -> IResult<LocatedSpan, Span> {
    map_res(key_str, |(word, span)| {
        if CONTROLLED_KEYWORDS
            .iter()
            .any(|k| word.eq_ignore_ascii_case(k))
        {
            Ok(span)
        } else {
            Err(())
        }
    })
    .parse_complete(i)
}

/// `NAME(n)`, where `accept` takes the word `NAME`: the word and `n`
#[inline]
fn counted_function(
    i: LocatedSpan,
    accept: fn(&str) -> bool,
) -> IResult<LocatedSpan, (Span, usize)> {
    map_res(
        (
            key_str,
            loss_sep,
            char('('),
            loss_sep,
            integer,
            loss_sep,
            char(')'),
        ),
        |((word, span), _, _, _, n, _, _)| {
            if accept(word) { Ok((span, n)) } else { Err(()) }
        },
    )
    .parse_complete(i)
}

/// `POLY(ndim)`
#[inline]
fn poly(i: LocatedSpan) -> IResult<LocatedSpan, usize> {
    let (i, (_, n)) = counted_function(i, |word| word.eq_ignore_ascii_case("POLY"))?;
    Ok((i, n))
}

/// `PWL(n)`, `NPWL(n)`, `PPWL(n)`, `AND(n)`, ...: the function and `n`
#[inline]
fn pwl_function(i: LocatedSpan) -> IResult<LocatedSpan, (Span, usize)> {
    counted_function(i, |word| {
        PWL_FUNCTIONS.iter().any(|k| word.eq_ignore_ascii_case(k))
    })
}

type Points = Vec<(ValueBuilder, ValueBuilder)>;

/// The points of a piecewise-linear controlled source, written `x1,y1 x2,y2`,
/// `(x1,y1) (x2,y2)` or `x1 y1 x2 y2`, with its parameters (`DELTA=`,
/// `SMOOTH=`, ...) among them
fn pwl_points(mut i: LocatedSpan) -> IResult<LocatedSpan, (Points, Vec<KeyValueBuilder>)> {
    let base = i;
    let mut coords = Vec::new();
    let mut params = Vec::new();
    while let Ok((j, ())) = node_sep(i) {
        if let Ok((k, kv)) = key_value(j) {
            params.push(kv);
            i = k;
        } else if let Ok((k, v)) = value(j) {
            coords.push(v);
            i = k;
        } else {
            break;
        }
    }
    let (i, _) = opt(trailing_delims).parse_complete(i)?;
    if coords.is_empty() || coords.len() % 2 != 0 {
        return fail(base, ErrorKind::Verify);
    }
    let points = coords
        .as_chunks::<2>()
        .0
        .iter()
        .map(|c| (c[0], c[1]))
        .collect();
    Ok((i, (points, params)))
}

/// For an `E`/`F`/`G`/`H` element written in a form that is not supported
/// (e.g. `DELAY`, `PWL(1)`, `LAPLACE`): the keyword and its position.
pub(in super::super) fn unsupported_controlled_form<'a>(
    i: LocatedSpan<'a>,
) -> Option<(&'a str, LocatedSpan<'a>)> {
    let (i, (first, _)) = name_char(i).ok()?;
    if !matches!(first.to_ascii_lowercase(), b'e' | b'f' | b'g' | b'h') {
        return None;
    }
    let (i, _) = (
        multiline_sep(name),
        multiline_sep(name),
        opt(multiline_sep(controlled_keyword)),
    )
        .parse_complete(i)
        .ok()?;
    unsupported_controlled_form_after_keyword(i)
}

/// A coefficient: a value that does not start a `key=value` parameter
#[inline]
fn coeff(i: LocatedSpan) -> IResult<LocatedSpan, ValueBuilder> {
    if key_value(i).is_ok() {
        return fail(i, ErrorKind::Verify);
    }
    value(i)
}

/// ``` spice
/// Exxx n+ n- [VCVS] in+ in- gain [k=v ...]
/// Exxx n+ n- [VCVS] POLY(ndim) in1+ in1- ... p0 p1 ... [k=v ...]
/// Exxx n+ n- VOL='expr' [k=v ...]
/// Fxxx n+ n- [CCCS] vsrc gain [k=v ...]
/// Fxxx n+ n- [CCCS] POLY(ndim) vsrc1 ... p0 p1 ... [k=v ...]
/// ```
pub(super) fn controlled(
    i: LocatedSpan,
    kind: ControlledKind,
) -> IResult<LocatedSpan, InstanceCtxBuilder> {
    // (nodes may be delimited by `(`, `)` and `,`: `E1 o 0 (p,n) 1`)
    let (i, (n1, n2, keyword)) = (
        preceded(node_sep, name),
        preceded(node_sep, name),
        opt(multiline_sep(controlled_keyword)),
    )
        .parse_complete(i)?;
    if let Some((_, pos)) = unsupported_controlled_form_after_keyword(i) {
        return fail(pos, ErrorKind::Verify);
    }
    let by_current = matches!(kind, ControlledKind::F | ControlledKind::H);
    let mut control = Control::default();
    let (i, poly) = opt(multiline_sep(poly)).parse_complete(i)?;
    let (i, pwl_fn) = match poly {
        Some(_) => (i, None),
        None => opt(multiline_sep(pwl_function)).parse_complete(i)?,
    };
    let i = if let Some(n) = poly.or(pwl_fn.map(|(_, n)| n)) {
        let i = control.inputs(i, n, by_current)?;
        match pwl_fn {
            Some((function, ndim)) => control.pwl_points(i, function, ndim)?,
            None => {
                let (i, coeffs) = many0(multiline_sep(coeff)).parse_complete(i)?;
                control.coeffs = coeffs;
                i
            }
        }
    } else if multiline_sep(key_value).parse_complete(i).is_ok() {
        // behavioral: `VOL='...'` or `CUR='...'`
        i
    } else {
        control.linear(i, by_current)?
    };
    let (i, more) = many0(multiline_sep(key_value)).parse_complete(i)?;
    let Control {
        ctrl_nodes,
        ctrl_sources,
        pwl,
        coeffs,
        mut params,
    } = control;
    params.extend(more);
    Ok((
        i,
        InstanceCtxBuilder::ControlledSource(ControlledSourceBuilder {
            kind,
            n1,
            n2,
            keyword,
            poly,
            pwl,
            ctrl_nodes,
            ctrl_sources,
            coeffs,
            params,
        }),
    ))
}

/// What controls a controlled source, read after its nodes and keyword
#[derive(Default)]
struct Control {
    /// The controlling node pairs (E, G)
    ctrl_nodes: Vec<(Span, Span)>,
    /// The controlling voltage sources (F, H)
    ctrl_sources: Vec<Span>,
    pwl: Option<Box<ControlledPwlBuilder>>,
    coeffs: Vec<ValueBuilder>,
    /// The parameters among the points of a PWL
    params: Vec<KeyValueBuilder>,
}

impl Control {
    /// The `n` inputs of a `POLY(n)` or `PWL(n)` form: `n` voltage sources
    /// when `by_current` (F, H), else `n` node pairs
    fn inputs<'a>(
        &mut self,
        i: LocatedSpan<'a>,
        n: usize,
        by_current: bool,
    ) -> Result<LocatedSpan<'a>, nom::Err<Error<LocatedSpan<'a>>>> {
        if by_current {
            let (i, sources) = count(preceded(node_sep, name), n).parse_complete(i)?;
            self.ctrl_sources = sources;
            Ok(i)
        } else {
            let (i, pairs) =
                count((preceded(node_sep, name), preceded(node_sep, name)), n).parse_complete(i)?;
            self.ctrl_nodes = pairs;
            Ok(i)
        }
    }

    /// The points of the PWL function `function` with `ndim` inputs, and
    /// the parameters among them
    fn pwl_points<'a>(
        &mut self,
        i: LocatedSpan<'a>,
        function: Span,
        ndim: usize,
    ) -> Result<LocatedSpan<'a>, nom::Err<Error<LocatedSpan<'a>>>> {
        let (i, (points, params)) = pwl_points(i)?;
        self.pwl = Some(Box::new(ControlledPwlBuilder {
            function,
            ndim,
            points,
        }));
        self.params = params;
        Ok(i)
    }

    /// The linear form: one voltage source (F, H: `by_current`) or one node
    /// pair (E, G), and the gain
    fn linear<'a>(
        &mut self,
        i: LocatedSpan<'a>,
        by_current: bool,
    ) -> Result<LocatedSpan<'a>, nom::Err<Error<LocatedSpan<'a>>>> {
        if by_current {
            let (i, (vsrc, gain)) =
                (preceded(node_sep, name), preceded(node_sep, value)).parse_complete(i)?;
            self.ctrl_sources.push(vsrc);
            self.coeffs = vec![gain];
            Ok(i)
        } else {
            let (i, (p, n, gain)) = (
                preceded(node_sep, name),
                preceded(node_sep, name),
                preceded(node_sep, value),
            )
                .parse_complete(i)?;
            self.ctrl_nodes.push((p, n));
            self.coeffs = vec![gain];
            Ok(i)
        }
    }
}

/// The unsupported-form check of [`unsupported_controlled_form`], after the keyword
#[inline]
fn unsupported_controlled_form_after_keyword(
    i: LocatedSpan<'_>,
) -> Option<(&str, LocatedSpan<'_>)> {
    let (j, ()) = item_sep(i).ok()?;
    let (_, (word, _)) = key_str(j).ok()?;
    UNSUPPORTED_CONTROLLED
        .iter()
        .any(|k| word.eq_ignore_ascii_case(k))
        .then_some((word, j))
}
