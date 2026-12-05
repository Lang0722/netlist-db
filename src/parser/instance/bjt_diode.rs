//! Q and D lines: the nodes, the model name and the numbers after it (see
//! `split_model`), then `key=value` parameters.
use super::super::tokens::ports_params;
use super::shared::CtxResult;
use super::split_model::{Split, split_model};
use crate::{
    err::ParseErrorInner,
    instance::{BJT_POSITIONAL, BJTBuilder, DIODE_POSITIONAL, DiodeBuilder, InstanceCtxBuilder},
    span::LocatedSpan,
};

/// `Qxxx nc nb ne [ns] mname [area] [OFF] params`. See `split_model`
/// for the model name.
#[inline]
pub(super) fn bjt(i: LocatedSpan<'_>) -> CtxResult<'_> {
    let start = i;
    let (i, (tokens, params)) = ports_params(i)?;
    let Split {
        nodes,
        mname,
        positional,
    } = split_model(start, tokens, "a BJT", &BJT_POSITIONAL, 4)?;
    if !(3..=4).contains(&nodes.len()) {
        return Err(ParseErrorInner::NodeCount {
            element: "a BJT",
            want: "3 or 4",
            found: nodes.len(),
        }
        .into());
    }
    Ok((
        i,
        InstanceCtxBuilder::BJT(BJTBuilder {
            nc: nodes[0],
            nb: nodes[1],
            ne: nodes[2],
            ns: nodes.get(3).copied(),
            mname,
            positional,
            params,
        }),
    ))
}

/// `Dxxx nplus nminus mname [area [pj]] [OFF] params`. See `split_model`
/// for the model name.
#[inline]
pub(super) fn diode(i: LocatedSpan<'_>) -> CtxResult<'_> {
    let start = i;
    let (i, (tokens, params)) = ports_params(i)?;
    let Split {
        nodes,
        mname,
        positional,
    } = split_model(start, tokens, "a diode", &DIODE_POSITIONAL, 2)?;
    if nodes.len() != 2 {
        return Err(ParseErrorInner::NodeCount {
            element: "a diode",
            want: "2",
            found: nodes.len(),
        }
        .into());
    }
    Ok((
        i,
        InstanceCtxBuilder::Diode(DiodeBuilder {
            nplus: nodes[0],
            nminus: nodes[1],
            mname,
            positional,
            params,
        }),
    ))
}
