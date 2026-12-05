//! X lines: the nodes, the name of the subckt (after a `/` in CDL) and
//! `key=value` parameters.
use super::super::tokens::{ports_params, span_text};
use super::shared::CtxResult;
use crate::{
    err::ParseErrorInner,
    instance::{InstanceCtxBuilder, SubcktBuilder},
    span::{LocatedSpan, Span},
};

/// `Xxxx n1 n2 ... subname params`, also with CDL's `/` before `subname`.
#[inline]
pub(super) fn subckt_call(i: LocatedSpan<'_>) -> CtxResult<'_> {
    let base = i;
    let (i, (mut nodes, params)) = ports_params(i)?;
    let Some(mut cktname) = nodes.pop() else {
        return Err(ParseErrorInner::NoSubcktName.into());
    };
    // CDL puts a `/` before the subckt name: `XI0 A B / INV` or `XI0 A B /INV`
    let text = span_text(base, cktname);
    if text.len() > 1 && text.starts_with('/') {
        cktname = Span::new(cktname.start + 1, cktname.end(), cktname.line_num.get());
    }
    if nodes.last().is_some_and(|n| span_text(base, *n) == "/") {
        nodes.pop();
    }
    Ok((
        i,
        InstanceCtxBuilder::Subckt(SubcktBuilder {
            nodes,
            cktname,
            params,
        }),
    ))
}
