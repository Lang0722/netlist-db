//! R, C and L lines: two nodes, then a model name and a value in the orders
//! that each element reads, the numbers after the value (`tc1`, `tc2`, …)
//! and `key=value` parameters.
use super::super::tokens::{key_value_str, multiline_sep, space, span_text};
use super::shared::{CtxResult, SpannedValue, no_continuation, no_value, spanned_value, two_nodes};
use crate::{
    ast::{KeyValueBuilder, ValueBuilder},
    err::{AN_INDUCTOR, Failure, ParseErrorInner},
    instance::{InstanceCtxBuilder, RCL_POSITIONAL, RclBuilder},
    span::{LocatedSpan, Span},
};
use nom::{
    IResult, Parser,
    character::char,
    combinator::{map, not, opt},
    sequence::terminated,
};

#[inline]
pub(super) fn resistor(i: LocatedSpan<'_>) -> CtxResult<'_> {
    // golden `res_value_model`
    let order = RclOrder::ModelFirst {
        otherwise: "reads the value as a third node and rejects the line",
    };
    let (i, r) = rcl_line(i, "r", "a resistor", order)?;
    Ok((i, InstanceCtxBuilder::Resistor(r)))
}

#[inline]
pub(super) fn capacitor(i: LocatedSpan<'_>) -> CtxResult<'_> {
    // golden `cap_value_model`
    let order = RclOrder::ModelFirst {
        otherwise: "does not read the value in this order and uses a capacitance of 0",
    };
    let (i, c) = rcl_line(i, "c", "a capacitor", order)?;
    Ok((i, InstanceCtxBuilder::Capacitor(c)))
}

#[inline]
pub(super) fn inductor(i: LocatedSpan<'_>) -> CtxResult<'_> {
    // golden `ind_value_model`: L reads "value, then model"
    let (i, l) = rcl_line(i, "l", AN_INDUCTOR, RclOrder::Either)?;
    Ok((i, InstanceCtxBuilder::Inductor(l)))
}

/// A token after the nodes that is not the key of a `key=value` parameter
/// (`r` in `r=1k` is a key), with its text.
#[inline]
fn bare_token(i: LocatedSpan) -> IResult<LocatedSpan, SpannedValue> {
    terminated(multiline_sep(spanned_value), not((space, char('=')))).parse_complete(i)
}

/// What a bare token after the nodes of an R, C or L line can be.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Word {
    /// A model name: one word of letters, digits, `_`, `.` and `:` that
    /// does not start with a digit, not in quotes (`rmod`, `nch.1`).
    Name,
    /// A name that starts with a digit: such a word that is not a number
    /// (`2n7002`), or a number with other letters after its scale
    /// (`5vnmos`, `33nmos`, `2umos`, `10pF`, see
    /// `netlist_expr::exact_number`). HSPICE rejects it as a model name
    /// (golden `mos_digit_model`).
    DigitFirst,
    /// An expression without quotes that is not one word (`rmod-1`,
    /// `x*2`): a value, or a name with a character that a model name does
    /// not have.
    Other,
    /// One number with at most one scale (`2u`, `1e-6`; also `1e-3k`,
    /// which HSPICE reads as 0.001, golden `units`), or an expression in
    /// quotes.
    Value,
}

/// What the token `text` (with value `v`) is (see [`Word`]).
fn word_kind(text: &str, v: &ValueBuilder) -> Word {
    match v {
        ValueBuilder::Num(_) if netlist_expr::exact_number(text).is_none() => Word::DigitFirst,
        ValueBuilder::Num(_) => Word::Value,
        ValueBuilder::Expr(_) => {
            let Some(first) = text.chars().next() else {
                return Word::Value;
            };
            if first == '\'' {
                return Word::Value;
            }
            let word = text
                .chars()
                .all(|c| c.is_alphanumeric() || matches!(c, '_' | '.' | ':'));
            match (word, first.is_ascii_digit()) {
                (true, false) => Word::Name,
                (true, true) => Word::DigitFirst,
                (false, _) => Word::Other,
            }
        }
    }
}

/// One item after the first token of an R, C or L line (see `rcl_line`).
pub(super) enum RclItem<'a> {
    /// A bare token (see `bare_token`), with its text.
    Token(SpannedValue),
    /// A `key=value` parameter, with the text of its key.
    Param(&'a str, KeyValueBuilder),
}

/// A bare token, else a `key=value` parameter, after its separator: as
/// `bare_token`, then `key_value_str`.
pub(super) fn rcl_item(i: LocatedSpan) -> IResult<LocatedSpan, RclItem> {
    match terminated(spanned_value, not((space, char('=')))).parse_complete(i) {
        Ok((rest, t)) => Ok((rest, RclItem::Token(t))),
        Err(_) => map(key_value_str, |(k, kv)| RclItem::Param(k, kv)).parse_complete(i),
    }
}

/// The orders of the model name and the value that an element reads: R and C
/// read the model name first, L reads either order.
#[derive(Debug, Clone, Copy)]
enum RclOrder {
    /// A value before the model name is not read: `otherwise` is what HSPICE
    /// does instead (R and C).
    ModelFirst { otherwise: &'static str },
    /// The model name may come before or after the value (L).
    Either,
}

/// The bare tokens after the nodes of an R, C or L line, before its first
/// `key=value` parameter
struct RclTokens {
    first: Option<SpannedValue>,
    second: Option<SpannedValue>,
    more: Vec<SpannedValue>,
}

/// The items after the nodes of an R, C or L line, as read
struct RclItems {
    tokens: RclTokens,
    /// The value of the `key=` parameter of the element's letter (`r=`; the
    /// last one wins)
    keyword: Option<ValueBuilder>,
    /// The other `key=value` parameters
    params: Vec<KeyValueBuilder>,
}

impl RclItems {
    /// Adds the parameter `kv`, whose key is `k`; `key` is the element's
    /// letter.
    fn add(&mut self, key: &str, k: &str, kv: KeyValueBuilder) {
        if k.eq_ignore_ascii_case(key) {
            // the last one wins
            self.keyword = Some(kv.v);
        } else {
            self.params.push(kv);
        }
    }
}

/// The model name, the value and the numbers after the value of an R, C or L
/// line
struct RclPlaces {
    model: Option<Span>,
    value: Option<ValueBuilder>,
    positional: Vec<SpannedValue>,
}

/// The two nodes, the model, the value, the numbers after the value and
/// the parameters of an R, C or L element (see `RclBuilder` for the
/// orders that are read). `key` is the element's letter (`r`, `c`, `l`),
/// and `element` names the element in an error (`a resistor`). `order` is
/// what HSPICE does with a value before the model name.
#[inline]
fn rcl_line<'a>(
    i: LocatedSpan<'a>,
    key: &'static str,
    element: &'static str,
    order: RclOrder,
) -> Result<(LocatedSpan<'a>, RclBuilder), Failure> {
    let (i, (n1, n2)) = two_nodes(i)?;
    let start = i;
    let (i, first) = opt(bare_token).parse_complete(i)?;
    if let Some((_, v)) = first
        && no_continuation(i.fragment())
    {
        // the common `R1 a b 1k` and `r1 a b 10.3 $X=0.1`: nothing can
        // follow
        return Ok((
            i,
            RclBuilder {
                n1,
                n2,
                model: None,
                value: Some(v),
                positional: Vec::new(),
                params: Vec::new(),
            },
        ));
    }
    let (i, items) = read_rcl_items(i, first, key);
    let RclPlaces {
        model,
        mut value,
        positional,
    } = classify_rcl(start, items.tokens, items.keyword.is_some(), element, order)?;
    if items.keyword.is_some() {
        value = items.keyword;
    }
    if value.is_none() && items.params.is_empty() {
        return Err(no_value(i, element, key));
    }
    Ok((
        i,
        RclBuilder {
            n1,
            n2,
            model,
            value,
            positional,
            params: items.params,
        },
    ))
}

/// The items of an R, C or L line at `i`, after the token `first` (`key` is
/// the element's letter). One pass over the rest of the statement: the tokens
/// after `first` (only when there is a `first`), then the `key=value`
/// parameters. Each separator (spaces, `$` comments, `+` lines) is read once,
/// and `no_continuation` ends the pass without a parse that fails.
fn read_rcl_items<'a>(
    mut i: LocatedSpan<'a>,
    first: Option<SpannedValue>,
    key: &'static str,
) -> (LocatedSpan<'a>, RclItems) {
    // `Vec::new` does not allocate: most lines have at most two tokens and
    // no parameters
    let mut items = RclItems {
        tokens: RclTokens {
            first,
            second: None,
            more: Vec::new(),
        },
        keyword: None,
        params: Vec::new(),
    };
    // the first `no_continuation` after `first` is known to be false
    let mut check = first.is_none();
    if first.is_some() {
        loop {
            if check && no_continuation(i.fragment()) {
                return (i, items);
            }
            check = true;
            let Ok((rest, item)) = multiline_sep(rcl_item).parse_complete(i) else {
                return (i, items);
            };
            i = rest;
            let tokens = &mut items.tokens;
            match item {
                RclItem::Token(t) if tokens.second.is_none() => tokens.second = Some(t),
                RclItem::Token(t) => tokens.more.push(t),
                RclItem::Param(k, kv) => {
                    items.add(key, k, kv);
                    break;
                }
            }
        }
    }
    // the parameters
    loop {
        if check && no_continuation(i.fragment()) {
            break;
        }
        check = true;
        let Ok((rest, (k, kv))) = multiline_sep(key_value_str).parse_complete(i) else {
            break;
        };
        i = rest;
        items.add(key, k, kv);
    }
    (i, items)
}

/// Which of the `tokens` (parsed from `start`) is the model name, the value,
/// and the numbers after the value, for an element (`element`) that reads
/// the orders of `order`. `keyword`: the line has the `key=` parameter of the
/// element's letter (`r=`), which gives the value.
///
/// A name that starts with a digit is an error in each place where a model
/// name can be: before `r=` or a value, and right after the value when no
/// model name came before it. In the other places (`tc1` after a model name
/// and a value, and `tc2`), a number with letters after it is read as HSPICE
/// reads a number, without the letters (golden `mos_suffix_letters`,
/// `units2`). An expression without quotes that is not one word (`rmod-1`)
/// is an error before a value, where a model name goes. `word_kind` runs
/// only where its result decides.
fn classify_rcl(
    start: LocatedSpan<'_>,
    tokens: RclTokens,
    keyword: bool,
    element: &'static str,
    order: RclOrder,
) -> Result<RclPlaces, Failure> {
    let line = RclText { start, element };
    let RclTokens {
        first,
        second,
        mut more,
    } = tokens;
    let (model, value) = match (first, second) {
        (None, _) => (None, None),
        // one token alone is the value
        (Some((_, v0)), None) if !keyword => (None, Some(v0)),
        (Some(t0), None) => line.before_keyword(t0)?,
        (Some(t0), Some(t1)) => line.first_two(t0, t1, order, &mut more)?,
    };
    line.check_positional(&more)?;
    Ok(RclPlaces {
        model,
        value,
        positional: more,
    })
}

/// The text of an R, C or L line (parsed from `start`), to tell its tokens
/// apart and to name them in an error. `element` names the element
/// (`a resistor`).
#[derive(Clone, Copy)]
struct RclText<'a> {
    start: LocatedSpan<'a>,
    element: &'static str,
}

impl<'a> RclText<'a> {
    fn text(self, sp: &Span) -> &'a str {
        span_text(self.start, *sp)
    }

    /// The model name and the value from the one token before `r=`: a word
    /// there is the model; a number or an expression there is a value that
    /// `r=` replaces.
    fn before_keyword(
        self,
        (s0, v0): SpannedValue,
    ) -> Result<(Option<Span>, Option<ValueBuilder>), Failure> {
        match word_kind(self.text(&s0), &v0) {
            Word::Name => Ok((Some(s0), None)),
            Word::DigitFirst => Err(Failure::at_word(self.not_model(&s0, true), s0)),
            Word::Other | Word::Value => Ok((None, Some(v0))),
        }
    }

    /// The model name and the value from the first two tokens, in the
    /// orders of `order`. When the second token is the first number after
    /// the value, it goes to the front of `more`.
    fn first_two(
        self,
        (s0, v0): SpannedValue,
        (s1, v1): SpannedValue,
        order: RclOrder,
        more: &mut Vec<SpannedValue>,
    ) -> Result<(Option<Span>, Option<ValueBuilder>), Failure> {
        match word_kind(self.text(&s0), &v0) {
            Word::Name => Ok((Some(s0), Some(v1))),
            Word::DigitFirst => Err(Failure::at_word(self.not_model(&s0, true), s0)),
            first_kind @ (Word::Other | Word::Value) => match word_kind(self.text(&s1), &v1) {
                Word::DigitFirst => Err(Failure::at_word(self.digit_first_after_value(&s1), s1)),
                Word::Name => match order {
                    RclOrder::ModelFirst { otherwise } => Err(Failure::at_word(
                        ParseErrorInner::ValueThenModel {
                            element: self.element,
                            model: self.text(&s1).to_owned(),
                            what: otherwise,
                        },
                        s1,
                    )),
                    RclOrder::Either => Ok((Some(s1), Some(v0))),
                },
                // `rmod-1 2k`: a model name with a character that model
                // names do not have, or an expression value without quotes
                _ if first_kind == Word::Other => {
                    Err(Failure::at_word(self.not_model(&s0, false), s0))
                }
                Word::Other | Word::Value => {
                    more.insert(0, (s1, v1));
                    Ok((None, Some(v0)))
                }
            },
        }
    }

    /// The numbers after the value: each a number, or an expression in
    /// quotes (HSPICE reads a quoted TC2 that goes on on a `+` line: golden
    /// `quoted_plus_tc`), and no more than `RCL_POSITIONAL` has names for.
    fn check_positional(self, more: &[SpannedValue]) -> Result<(), Failure> {
        if let Some((sp, _)) = more
            .iter()
            .find(|(sp, v)| !matches!(v, ValueBuilder::Num(_)) && !self.text(sp).starts_with('\''))
        {
            let err = ParseErrorInner::BadPositional {
                element: self.element,
                token: self.text(sp).to_owned(),
                names: &RCL_POSITIONAL,
            };
            return Err(Failure::at_word(err, *sp));
        }
        if more.len() > RCL_POSITIONAL.len() {
            let err = ParseErrorInner::TooManyValues {
                element: self.element,
                found: more.len(),
                names: &RCL_POSITIONAL,
                after: "its value",
            };
            // (the first value that has no name)
            return Err(Failure::at_word(err, more[RCL_POSITIONAL.len()].0));
        }
        Ok(())
    }

    /// A word right after the value, with no model name before it: R and C
    /// read no model name there (golden `res_value_model`,
    /// `cap_value_model`), so it is the place of `tc1`; L reads its model
    /// name there (golden `ind_value_model`).
    fn digit_first_after_value(self, sp: &Span) -> ParseErrorInner {
        ParseErrorInner::DigitFirstModel {
            element: self.element,
            name: self.text(sp).to_owned(),
            or_number: true,
            after_value: true,
        }
    }

    /// The first token, in the place of the model name (before a value or
    /// `r=`), is not a model name.
    fn not_model(self, sp: &Span, digit_first: bool) -> ParseErrorInner {
        ParseErrorInner::NotModelName {
            element: self.element,
            token: self.text(sp).to_owned(),
            digit_first,
        }
    }
}
