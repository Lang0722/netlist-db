//! K lines: the two coupled inductors and the coupling, positional or `K=`.
use super::super::tokens::{multiline_sep, name, span_text};
use super::shared::{args, fail};
use crate::{
    instance::{InstanceCtxBuilder, MutualInductorBuilder},
    span::LocatedSpan,
};
use nom::{IResult, Parser, error::ErrorKind};

/// `Kxxx Lyyy Lzzz [K=]coupling`
#[inline]
pub(super) fn mutual_inductor(i: LocatedSpan) -> IResult<LocatedSpan, InstanceCtxBuilder> {
    let base = i;
    let (i, (l1, l2, (positional, mut params))) =
        (multiline_sep(name), multiline_sep(name), args).parse_complete(i)?;
    let keyed = params
        .iter()
        .position(|kv| span_text(base, kv.k).eq_ignore_ascii_case("k"))
        .map(|idx| params.remove(idx).v);
    let coupling = match (keyed, positional.as_slice()) {
        (Some(k), []) => k,
        (None, [(_, k)]) => *k,
        _ => return fail(base, ErrorKind::Verify),
    };
    Ok((
        i,
        InstanceCtxBuilder::MutualInductor(MutualInductorBuilder {
            l1,
            l2,
            coupling,
            params,
        }),
    ))
}
