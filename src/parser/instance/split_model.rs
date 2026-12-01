//! The words before the parameters of an M, Q or D line: which are the
//! nodes, which is the model name, and which are the numbers after it.
use super::super::tokens::span_text;
use super::shared::SpannedValue;
use crate::{
    ast::ValueBuilder,
    err::ParseErrorInner,
    instance::{gives_no_value, plain_word},
    span::{LocatedSpan, Span},
};

/// The nodes, the model name and the numbers after it, of an `M`, `D` or
/// `Q` line.
pub(super) struct Split {
    pub(super) nodes: Vec<Span>,
    pub(super) mname: Span,
    pub(super) positional: Vec<SpannedValue>,
}

/// Splits the tokens before the parameters of an `M`, `D` or `Q` line
/// (`tokens`, parsed from `start`) into the nodes, the model name and the
/// numbers after the model name. `element` names the element in an error
/// (`a MOSFET`), `names` are the names of the numbers, and `full_nodes` is
/// the largest usual node count (4 for M and Q, 2 for D).
///
/// The model name is the last token that does not start as a number and
/// gives a value (see [`gives_no_value`]), so node names can be numbers
/// (`M1 1 2 3 4 nch`). After
/// it, a bare `OFF` (an initial-condition flag) is dropped, but with no `names`
/// it stays at its place (see [`crate::instance::is_off`]). The other tokens are
/// the values of `names`, in that order:
///
/// - one number with at most one scale factor (`2u`, `1e-6`, `0.5`,
///   `1e-3k`; see `netlist_expr::scan_number_exact`);
/// - a number with other letters after it (`2umos`: HSPICE ignores the
///   letters, golden `mos_suffix_letters`), but only after `full_nodes`
///   nodes. Else it can be the model name, and a model name that starts
///   with a digit is an error (golden `mos_digit_model`, `5vnmos`).
///
/// Any other token there (`2n7002`) is a model name that starts with a
/// digit: an error. More values than `names` are an error, but with no
/// `names` any number of values is read.
///
/// With no `names` (a MOSFET), a number with an operator after it (`2u*1`) is an
/// expression, and after `full_nodes` nodes any other token that starts with a
/// number is that number (see [`plain_word`]).
pub(super) fn split_model(
    start: LocatedSpan,
    mut tokens: Vec<Span>,
    element: &'static str,
    names: &'static [&'static str],
    full_nodes: usize,
) -> Result<Split, ParseErrorInner> {
    let text = |s: &Span| span_text(start, *s);
    let off = gives_no_value;
    let digit_first = |name: &str| ParseErrorInner::DigitFirstModel {
        element,
        name: name.to_owned(),
        or_number: true,
        after_value: false,
    };
    // One pass from the end: each token is scanned once. After the model
    // name, the first token that is not one number (`2n7002`), and the
    // first that is not one exact number (`2umos` too); with no model
    // name, the last token that is not one exact number.
    let mut positional = Vec::new();
    let mut first_not_number = None;
    let mut first_inexact = None;
    let mut last_inexact = None;
    let mut m = tokens.len();
    let mname = loop {
        let Some(k) = m.checked_sub(1) else {
            // no name: a token that is not one number is a model name that
            // starts with a digit
            return Err(match last_inexact {
                Some(t) => digit_first(t),
                None => ParseErrorInner::NoModel { element },
            });
        };
        m = k;
        let t = text(&tokens[k]);
        match netlist_expr::scan_number_exact(t) {
            None if off(t) => {
                if names.is_empty() {
                    positional.push((tokens[k], ValueBuilder::Expr(tokens[k])));
                }
            }
            None => break tokens[k],
            Some((f, n, exact)) => {
                if names.is_empty() && plain_word(t).is_none() {
                    positional.push((tokens[k], ValueBuilder::Expr(tokens[k])));
                    continue;
                }
                if n != t.len() {
                    first_not_number = Some(t);
                }
                if n != t.len() || !exact {
                    first_inexact = Some(t);
                    last_inexact = last_inexact.or(Some(t));
                }
                positional.push((tokens[k], ValueBuilder::Num(f)));
            }
        }
    };
    if let Some(t) = if m < full_nodes {
        first_inexact
    } else if names.is_empty() {
        None
    } else {
        first_not_number
    } {
        return Err(digit_first(t));
    }
    if !names.is_empty() && positional.len() > names.len() {
        return Err(ParseErrorInner::TooManyValues {
            element,
            found: positional.len(),
            names,
            after: "its model name",
        });
    }
    positional.reverse();
    tokens.truncate(m);
    Ok(Split {
        nodes: tokens,
        mname,
        positional,
    })
}
