//! The words before the parameters of an M, Q or D line: which are the
//! nodes, which is the model name, and which are the numbers after it.
use super::super::tokens::span_text;
use super::shared::SpannedValue;
use crate::{
    ast::ValueBuilder,
    err::{Failure, ParseErrorInner},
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
) -> Result<Split, Failure> {
    let digit_first = |word: Span| {
        let err = ParseErrorInner::DigitFirstModel {
            element,
            name: span_text(start, word).to_owned(),
            or_number: true,
            after_value: false,
        };
        Failure::at_word(err, word)
    };
    let tail = match scan_from_end(start, &tokens, names) {
        Ok(tail) => tail,
        // no name: a token that is not one number is a model name that
        // starts with a digit
        Err(Some(t)) => return Err(digit_first(t)),
        Err(None) => return Err(ParseErrorInner::NoModel { element }.into()),
    };
    let ModelTail {
        model_at,
        mut positional,
        first_not_number,
        first_inexact,
    } = tail;
    if let Some(t) = if model_at < full_nodes {
        first_inexact
    } else if names.is_empty() {
        None
    } else {
        first_not_number
    } {
        return Err(digit_first(t));
    }
    if !names.is_empty() && positional.len() > names.len() {
        let err = ParseErrorInner::TooManyValues {
            element,
            found: positional.len(),
            names,
            after: "its model name",
        };
        // (the values are last first: the first one that has no name)
        let extra = positional[positional.len() - 1 - names.len()].0;
        return Err(Failure::at_word(err, extra));
    }
    positional.reverse();
    let mname = tokens[model_at];
    tokens.truncate(model_at);
    Ok(Split {
        nodes: tokens,
        mname,
        positional,
    })
}

/// The model name of an M, D or Q line and what comes after it, as
/// [`scan_from_end`] finds them
struct ModelTail {
    /// The index of the model name in the tokens
    model_at: usize,
    /// The values after the model name, last first
    positional: Vec<SpannedValue>,
    /// After the model name, the first token that is not one number
    /// (`2n7002`)
    first_not_number: Option<Span>,
    /// After the model name, the first token that is not one exact number
    /// (`2umos` too)
    first_inexact: Option<Span>,
}

/// One pass over `tokens` (parsed from `start`) from the end, up to the model
/// name: each token is scanned once (see [`split_model`] for the rules and
/// `names`). With no model name, the error is the last token that is not
/// one exact number, if there is one.
fn scan_from_end<'a>(
    start: LocatedSpan<'a>,
    tokens: &[Span],
    names: &'static [&'static str],
) -> Result<ModelTail, Option<Span>> {
    let text = |s: &Span| span_text(start, *s);
    let mut positional = Vec::new();
    let mut first_not_number = None;
    let mut first_inexact = None;
    let mut last_inexact = None;
    let mut m = tokens.len();
    loop {
        let Some(k) = m.checked_sub(1) else {
            return Err(last_inexact);
        };
        m = k;
        let t = text(&tokens[k]);
        match netlist_expr::scan_number_exact(t) {
            None if gives_no_value(t) => {
                if names.is_empty() {
                    positional.push((tokens[k], ValueBuilder::Expr(tokens[k])));
                }
            }
            None => {
                return Ok(ModelTail {
                    model_at: k,
                    positional,
                    first_not_number,
                    first_inexact,
                });
            }
            Some((f, n, exact)) => {
                if names.is_empty() && plain_word(t).is_none() {
                    positional.push((tokens[k], ValueBuilder::Expr(tokens[k])));
                    continue;
                }
                if n != t.len() {
                    first_not_number = Some(tokens[k]);
                }
                if n != t.len() || !exact {
                    first_inexact = Some(tokens[k]);
                    last_inexact = last_inexact.or(Some(tokens[k]));
                }
                positional.push((tokens[k], ValueBuilder::Num(f)));
            }
        }
    }
}
