//! V and I lines: two nodes, then the source: a DC value, an AC magnitude
//! and phase, one transient function with its arguments, and `key=value`
//! parameters.
use super::super::{
    lines::{plus_line_after, statement_end},
    tokens::{equal, loss_sep, multiline_sep, name_str, space, span_text},
};
use super::shared::{
    CtxResult, SpannedValue, no_value, spanned_group_value, spanned_value, two_nodes,
};
use crate::{
    ast::{KeyValueBuilder, ValueBuilder},
    err::{Failure, ParseErrorInner},
    instance::{
        CurrentBuilder, InstanceCtxBuilder, SourceBuilder, SourceFuncBuilder, VoltageBuilder,
    },
    span::{LocatedSpan, Span},
};
use nom::{
    IResult, Input as _, Parser,
    branch::alt,
    character::char,
    combinator::{map, not, opt},
    error::{Error, ErrorKind},
    sequence::{preceded, terminated},
};

/// The transient functions of V and I elements (any letter case).
const SOURCE_FUNCS: [&str; 8] = ["pulse", "sin", "exp", "pwl", "sffm", "am", "pat", "lfsr"];

/// True when the word `t` is a keyword of a V or I line: `DC`, `AC` or a
/// function name.
fn source_keyword(t: &str) -> bool {
    t.eq_ignore_ascii_case("dc")
        || t.eq_ignore_ascii_case("ac")
        || SOURCE_FUNCS.iter().any(|f| t.eq_ignore_ascii_case(f))
}

/// A value of a V or I line (see `spanned_value`) that is not a keyword
/// (see `source_keyword`). A function call written with no space in it
/// (`SIN(0,1,1meg)`) is one token, so its name before the `(` is checked:
/// such a token is the function, never a value.
fn source_value(i: LocatedSpan) -> IResult<LocatedSpan, SpannedValue> {
    let (rest, (sp, v)) = spanned_value(i)?;
    if matches!(v, ValueBuilder::Expr(_)) {
        let t = span_text(i, sp);
        if source_keyword(t.split_once('(').map_or(t, |(name, _)| name)) {
            return Err(nom::Err::Error(nom::error::Error::new(i, ErrorKind::Tag)));
        }
    }
    Ok((rest, (sp, v)))
}

/// A value on a V or I line after its separator: a `source_value` that is
/// not the key of a `key=value` parameter.
fn source_operand(i: LocatedSpan) -> IResult<LocatedSpan, SpannedValue> {
    terminated(multiline_sep(source_value), not((space, char('=')))).parse_complete(i)
}

/// The AC phase after the AC magnitude, when there is one: a value after
/// spaces (`AC 1 90`, golden `src_ac_phase`) or after a comma (`AC=1,90`,
/// `AC 1, 90`: HSPICE manual `AC=acmag, acphase`; not probed). A function
/// is never the phase (`AC 1 SIN(0,1,1meg)`). When `repeat` (after a PWL
/// with no repeat flag yet), a bare `R` is the repeat flag of the PWL,
/// never the phase (golden `pwl_ac_r`). `element` names the element in an
/// error (`a voltage source`).
fn ac_phase<'a>(
    i: LocatedSpan<'a>,
    element: &'static str,
    repeat: bool,
) -> Result<(LocatedSpan<'a>, Option<SpannedValue>), Failure> {
    let flag =
        |at: &LocatedSpan<'a>, sp: &Span| repeat && span_text(*at, *sp).eq_ignore_ascii_case("r");
    if let Ok((after, _)) = (space, char(',')).parse_complete(i) {
        let Some((rest, phase)) = alt((source_operand, preceded(space, source_value)))
            .parse_complete(after)
            .ok()
            .filter(|(_, (sp, _))| !flag(&after, sp))
        else {
            return Err(ParseErrorInner::BadSource {
                element,
                what: "the `,` after the AC magnitude has no AC phase after it",
            }
            .into());
        };
        return Ok((rest, Some(phase)));
    }
    match opt(source_operand).parse_complete(i)? {
        (_, Some((sp, _))) if flag(&i, &sp) => Ok((i, None)),
        res => Ok(res),
    }
}

/// `key=value` with the text of the value.
fn key_token<'a>(i: LocatedSpan<'a>) -> IResult<LocatedSpan<'a>, (&'a str, Span, SpannedValue)> {
    map((name_str, equal(spanned_group_value)), |((s, k), t)| {
        (s, k, t)
    })
    .parse_complete(i)
}

/// The arguments of a source function, after its name: the text between
/// the parentheses (`PULSE(0,1,0,1n)`, `SIN (0 1 1meg)`), or the values up
/// to the next keyword or `key=value` (`PULSE 0 1 0 1n`, golden
/// `src_forms`). The arguments can use commas or spaces and continue on
/// `+` lines. Without parentheses, the values of a PWL (`pwl`) also end
/// at a bare `R`: it is the repeat flag, not an argument (golden
/// `pwl_repeat_noparen`), and they can be absent before `PWLFILE=`, so the
/// span is empty (`PWL PWLFILE=wave.csv`).
fn func_args<'a>(
    i: LocatedSpan<'a>,
    element: &'static str,
    pwl: bool,
) -> Result<(LocatedSpan<'a>, Span), Failure> {
    if let Ok((after, _)) = (loss_sep, char('(')).parse_complete(i) {
        let Some(len) = func_args_len(after.fragment()) else {
            return Err(ParseErrorInner::BadSource {
                element,
                what: "the `(` of its transient function does not close on its logical line",
            }
            .into());
        };
        let (rest, args) = after.take_split(len);
        let (rest, _) = char(')').parse_complete(rest)?;
        // without the spaces and `+` markers around the arguments
        let (from, _) = loss_sep(args)?;
        let args = args.take_from((from.location_offset() - args.location_offset()).min(len));
        let text = args.fragment();
        let args = args.take(text.trim_end_matches([' ', '\t', '\r']).len());
        if crate::instance::source_args(args.fragment()).contains(['{', '}']) {
            // golden `brace_fn_unquoted`, and in quotes `brace_quoted_fn`
            // (HSPICE reads `'{a}'` as the name `[a]`), as in an element
            // value (`param_braces`, `brace_quoted_elem`; see `unquote`)
            return Err(ParseErrorInner::BadSource {
                element,
                what: "`{...}` in the arguments of its transient function: HSPICE rejects `{` and `}`, also inside quotes. Write the expression in quotes without braces, `'...'`",
            }.into());
        }
        return Ok((rest, args.into()));
    }
    let arg = |at: LocatedSpan<'a>| {
        // (commas are delimiters too: `PWL 0n 0, 4n 0, 4.05n 5`)
        match (space, char(',')).parse_complete(at) {
            Ok((after, _)) => alt((source_operand, preceded(space, source_value)))
                .parse_complete(after)
                .ok(),
            Err::<_, nom::Err<Error<_>>>(_) => source_operand(at).ok(),
        }
        .filter(|(_, (sp, _))| !(pwl && span_text(at, *sp).eq_ignore_ascii_case("r")))
    };
    let Some((mut rest, (first, _))) = arg(i) else {
        if pwl
            && multiline_sep(name_str)
                .parse_complete(i)
                .is_ok_and(|(_, (word, _))| word.eq_ignore_ascii_case("pwlfile"))
        {
            return Ok((i, i.take(0).into()));
        }
        return Err(ParseErrorInner::BadSource {
            element,
            what: "its transient function has no arguments",
        }
        .into());
    };
    let mut last = first;
    while let Some((r, (sp, _))) = arg(rest) {
        last = sp;
        rest = r;
    }
    Ok((
        rest,
        Span::new(first.start, last.end(), first.line_num.get()),
    ))
}

/// The length of the arguments at the start of `s` (after the `(` of a
/// source function), up to the `)` that closes the function. Parentheses
/// nest, and a `'…'` expression or a comment (`$ …` outside quotes, or a
/// `*` line between `+` lines) does not count. A `'…'` expression can go
/// on on a `+` line (HSPICE reads `PWL(0 '0.3` / `+ *1' 1n 1)` as 0.3:
/// golden `quoted_plus_pwl`). `None` when the function does not close on
/// its logical line.
fn func_args_len(s: &str) -> Option<usize> {
    let b = s.as_bytes();
    let mut depth = 1_usize;
    let mut inside = false;
    let mut k = 0;
    while k < b.len() {
        match b[k] {
            b'\'' => inside = !inside,
            b'(' if !inside => depth += 1,
            b')' if !inside => {
                depth -= 1;
                if depth == 0 {
                    return Some(k);
                }
            }
            b'$' if !inside => {
                k += s[k..].find('\n').unwrap_or(s.len() - k);
                continue;
            }
            // the next line that is not blank and not a comment line must
            // be a `+` line; inside quotes too, where the reader of the
            // statement reports such a line (HSPICE rejects it: golden
            // `quoted_blank_line`, `quoted_cmtline`)
            b'\n' => {
                k += plus_line_after(&s[k..])?;
                continue;
            }
            _ => {}
        }
        k += 1;
    }
    None
}

/// The source of a V or I line after its nodes (see `SourceBuilder`).
/// `element` names the element in an error (`a voltage source`).
fn source_spec<'a>(
    mut i: LocatedSpan<'a>,
    element: &'static str,
) -> Result<(LocatedSpan<'a>, SourceBuilder), Failure> {
    let mut reader = SourceReader {
        element,
        src: SourceBuilder::default(),
        items: 0,
        repeat: false,
    };
    loop {
        i = if let Ok((rest, kv)) = multiline_sep(key_token).parse_complete(i) {
            reader.key_value(rest, kv)?
        } else if let Ok((after, (word, wspan))) = multiline_sep(name_str).parse_complete(i)
            && (source_keyword(word) || reader.repeat && word.eq_ignore_ascii_case("r"))
        {
            reader.keyword(after, word, wspan)?
        } else if reader.items == 0
            && let Ok((rest, dc)) = source_operand(i)
        {
            // a value with no keyword is the DC value as the first item
            reader.src.dc = Some(dc);
            rest
        } else {
            break;
        };
        reader.items += 1;
    }
    // No source part: a 0 V (0 A) source (HSPICE manual: `Vxxx n+ n-
    // <<DC=> dcval> <tranfun> <AC=acmag, <acphase>>`, each part optional;
    // not probed).
    if reader.items == 0 && statement_end(i).is_err() {
        return Err(Failure::at(no_value(i, element, "dc"), i));
    }
    Ok((i, reader.src))
}

/// The source of a V or I line, as its items are read (see
/// [`source_spec`])
struct SourceReader {
    /// Names the element in an error (`a voltage source`)
    element: &'static str,
    src: SourceBuilder,
    /// The number of items read
    items: usize,
    /// A bare `R` may come after a PWL function, once (golden `pwl_repeat`,
    /// `pwl_repeat_noparen`, `pwl_ac_r`), also after `R=` (golden
    /// `pwl_repeat_key_bare`: the last one wins).
    repeat: bool,
}

impl SourceReader {
    /// golden `src_order_fn_first`
    #[cold]
    fn fn_before_dc(&self) -> ParseErrorInner {
        ParseErrorInner::BadSource {
            element: self.element,
            what: "a transient function comes before `DC`, so HSPICE reads that `dc` as a parameter name and rejects the line. Write `DC` first",
        }
    }

    /// A `key=value` item (`DC=1`, `AC=1,90`, `TD=1n`), read up to `rest`;
    /// gives where the next item starts.
    fn key_value<'a>(
        &mut self,
        rest: LocatedSpan<'a>,
        (k, kspan, (vspan, v)): (&str, Span, SpannedValue),
    ) -> Result<LocatedSpan<'a>, Failure> {
        if k.eq_ignore_ascii_case("dc") {
            if self.src.func.is_some() {
                return Err(self.fn_before_dc().into());
            }
            self.src.dc = Some((vspan, v));
            Ok(rest)
        } else if k.eq_ignore_ascii_case("ac") {
            self.src.ac_mag = Some((vspan, v));
            let (rest, phase) = ac_phase(rest, self.element, self.repeat)?;
            self.src.ac_phase = phase;
            Ok(rest)
        } else {
            self.src.params.push(KeyValueBuilder { k: kspan, v });
            Ok(rest)
        }
    }

    /// A keyword item: the repeat flag `R`, `DC value`, `AC mag [phase]` or a
    /// transient function, whose word `word` (at `wspan`) ends at `after`;
    /// gives where the next item starts.
    fn keyword<'a>(
        &mut self,
        after: LocatedSpan<'a>,
        word: &str,
        wspan: Span,
    ) -> Result<LocatedSpan<'a>, Failure> {
        let element = self.element;
        if word.eq_ignore_ascii_case("r") {
            // golden `pwl_repeat`, `pwl_repeat_td`: `.option list`
            // gives the repeat time 0 for `R` and for `R=0`
            self.src.params.push(KeyValueBuilder {
                k: wspan,
                v: ValueBuilder::Num(0.0),
            });
            self.repeat = false;
            Ok(after)
        } else if word.eq_ignore_ascii_case("dc") {
            if self.src.func.is_some() {
                return Err(self.fn_before_dc().into());
            }
            let Ok((rest, dc)) = source_operand(after) else {
                return Err(ParseErrorInner::BadSource {
                    element,
                    what: "`DC` has no value after it",
                }
                .into());
            };
            self.src.dc = Some(dc);
            Ok(rest)
        } else if word.eq_ignore_ascii_case("ac") {
            let Ok((rest, mag)) = source_operand(after) else {
                return Err(ParseErrorInner::BadSource {
                    element,
                    what: "`AC` has no magnitude after it",
                }
                .into());
            };
            self.src.ac_mag = Some(mag);
            let (rest, phase) = ac_phase(rest, element, self.repeat)?;
            self.src.ac_phase = phase;
            Ok(rest)
        } else {
            self.function(after, word, wspan)
        }
    }

    /// The transient function `word` (at `wspan`) and its arguments after
    /// `after`; gives where the next item starts.
    fn function<'a>(
        &mut self,
        after: LocatedSpan<'a>,
        word: &str,
        wspan: Span,
    ) -> Result<LocatedSpan<'a>, Failure> {
        if self.src.func.is_some() {
            return Err(ParseErrorInner::BadSource {
                element: self.element,
                what: "two transient functions. Write one",
            }
            .into());
        }
        self.repeat = word.eq_ignore_ascii_case("pwl");
        let (rest, args) = match func_args(after, self.element, self.repeat) {
            Ok(ok) => ok,
            // not a function after all: a parameter named `exp`
            Err(_) if self.items == 0 && statement_end(after).is_ok() => {
                self.src.dc = Some((wspan, ValueBuilder::Expr(wspan)));
                return Ok(after);
            }
            Err(e) => return Err(e),
        };
        self.src.func = Some(SourceFuncBuilder { name: wspan, args });
        Ok(rest)
    }
}

/// A V or I line after its name: its two nodes and its source, which `wrap`
/// makes the element (`element` names it in an error)
#[inline]
fn two_node_source<'a>(
    i: LocatedSpan<'a>,
    element: &'static str,
    wrap: fn(Span, Span, Box<SourceBuilder>) -> InstanceCtxBuilder,
) -> CtxResult<'a> {
    let (i, (n1, n2)) = two_nodes(i)?;
    let (i, source) = source_spec(i, element)?;
    Ok((i, wrap(n1, n2, Box::new(source))))
}

#[inline]
pub(super) fn voltage(i: LocatedSpan<'_>) -> CtxResult<'_> {
    two_node_source(i, "a voltage source", |n1, n2, source| {
        InstanceCtxBuilder::Voltage(VoltageBuilder { n1, n2, source })
    })
}

#[inline]
pub(super) fn current(i: LocatedSpan<'_>) -> CtxResult<'_> {
    two_node_source(i, "a current source", |n1, n2, source| {
        InstanceCtxBuilder::Current(CurrentBuilder { n1, n2, source })
    })
}
