//! Values: a number, an expression in quotes, or an expression without
//! quotes with its groups in parentheses, and the value after the `=` of
//! `key=value`, which reads more forms.
use super::super::lines::plus_line_after;
use super::raw_span;
use super::words::{dquote, float_unit, is_formula, quoted};
use crate::{
    ast::ValueBuilder,
    span::{LocatedSpan, Span},
};
use nom::{IResult, Input, Parser, character::char, error::ErrorKind};

/// Whether `s` is an unquoted expression as a whole, such as
/// `agauss(0,0,'2*p1')`
pub(crate) fn is_formula_text(s: &str) -> bool {
    assigned_value(crate::span::span(s, 0)).is_ok_and(|(rest, _)| rest.is_empty())
}

/// Whether a `$` at `end` of `s`, an expression without quotes, is in a name: the
/// last word before it starts with a letter. After a number, a `$` starts a
/// comment (`l=1u$ w=9u`, `l=a$b*2`: decks `cm_dollar_*`). `named` is 0, or the
/// offset after an earlier `$` that is in a name: the search for the start of the
/// word stops there, so that many `$` in a word take linear time.
fn dollar_in_name(s: &str, named: usize, end: usize) -> bool {
    let text = &s[named..end];
    let word = text
        .rsplit(|c: char| !(c.is_alphanumeric() || "_.$".contains(c)))
        .next()
        .unwrap_or_default();
    (named > 0 && word.len() == text.len())
        || word.starts_with(|c: char| c.is_alphabetic() || c == '_')
}

/// An expression without quotes: formula characters, and groups in
/// parentheses after them, such as `agauss(1k,0.1k,3)` (HSPICE accepts it,
/// golden `stat_nominal`) or `2*(a+b)`. A group has no spaces, quotes or `$`
/// in it, except at the end of a line where it goes on on a `+` line (see
/// [`paren_group_len`]). The expression ends before a `(` whose group does
/// not close in its statement. A group can start the value: HSPICE reads
/// `r1 1 0 (3k)` and `v1 1 0 (1)` (probes on P-2019.06).
#[inline]
pub(super) fn formula(i: LocatedSpan) -> IResult<LocatedSpan, Span> {
    let s = i.fragment();
    // a `*` starts an inline comment
    if s.starts_with('*') {
        return Err(nom::Err::Error(nom::error::Error::new(
            i,
            ErrorKind::TakeWhile1,
        )));
    }
    let (mut end, mut named) = (0, 0);
    loop {
        end = s[end..]
            .find(|c: char| !is_formula(c))
            .map_or(s.len(), |n| end + n);
        if s[end..].starts_with('$') && dollar_in_name(s, named, end) {
            end += 1;
            named = end;
            continue;
        }
        match paren_group_len(&s[end..]) {
            Some(n) => end += n,
            None => break,
        }
    }
    if end == 0 {
        return Err(nom::Err::Error(nom::error::Error::new(
            i,
            ErrorKind::TakeWhile1,
        )));
    }
    let (rest, taken) = i.take_split(end);
    Ok((rest, taken.into()))
}

/// An expression without quotes after the `=` of `key=value`: formula
/// characters and `( ... )` groups that close on the line. Unlike in
/// [`formula`], a group here can hold spaces and can start the value:
/// HSPICE reads `.param p=max(1k, 3k)`, `w=(3k)` and `(1+2)*1k`, on `.param`,
/// `.subckt`, `.model`, `X` and `M` lines (probes on P-2019.06). A quote in a
/// group is rejected there: "the argument "3*1k" of function "max(1k," cannot
/// use quotation marks", except in the calls of [`QUOTED_ARG_FUNCTIONS`]. No
/// `(` of a source function comes here, because it has no `=` before it.
pub(super) fn assigned_formula(i: LocatedSpan) -> IResult<LocatedSpan, Span> {
    let s: &str = i.fragment();
    if s.starts_with('*') {
        return Err(nom::Err::Error(nom::error::Error::new(
            i,
            ErrorKind::TakeWhile1,
        )));
    }
    let (mut end, mut named) = (0, 0);
    while let Some(c) = s[end..].chars().next() {
        if c == '$' && dollar_in_name(s, named, end) {
            end += 1;
            named = end;
        } else if is_formula(c) {
            end += c.len_utf8();
        } else if c == '(' {
            match balanced_group(&s[end..]) {
                Some(len) => end += len,
                None => break,
            }
        } else {
            break;
        }
    }
    if end == 0 {
        Err(nom::Err::Error(nom::error::Error::new(
            i,
            ErrorKind::TakeWhile1,
        )))
    } else {
        Ok((i.take_from(end), i.take(end).into()))
    }
}

/// Length of the `( ... )` group at the start of `s` (which starts with `(`);
/// `None` if it holds a quote, or if it is not closed on the same line.
pub(super) fn balanced_group(s: &str) -> Option<usize> {
    debug_assert!(s.starts_with('('));
    let mut depth = 0_usize;
    for (idx, c) in s.char_indices() {
        match c {
            '\n' | '\'' | '"' => return None,
            '(' => depth += 1,
            ')' => {
                depth -= 1;
                if depth == 0 {
                    return Some(idx + 1);
                }
            }
            _ => {}
        }
    }
    None
}

/// The length of the group in parentheses at the start of `s`, nested
/// groups included, or `None` when `s` does not start with a group that
/// closes before a space, a quote, a `$` or the end of its statement. At
/// the end of a line (after spaces and a `$` comment), the group goes on on
/// the next `+` line, after blank lines and comment lines (see
/// [`plus_line_after`]): HSPICE reads `.param p=max(1k,` / `+ 3k)` as 3k,
/// also with a blank line between (golden `paren_plus_call`,
/// `paren_blank_call`). It rejects a `*` comment line there (golden
/// `paren_cmtline_call`), which the text keeps for the reader of the
/// statement to report.
fn paren_group_len(s: &str) -> Option<usize> {
    if !s.starts_with('(') {
        return None;
    }
    let b = s.as_bytes();
    let mut depth = 0_usize;
    let mut k = 0;
    while k < b.len() {
        match b[k] {
            b'(' => depth += 1,
            b')' => {
                depth -= 1;
                if depth == 0 {
                    return Some(k + 1);
                }
            }
            b'\'' | b'"' => return None,
            b' ' | b'\t' | b'\r' | b'\n' | b'$' => {
                // only spaces and a `$` comment up to the end of the line
                while matches!(b.get(k), Some(b' ' | b'\t' | b'\r')) {
                    k += 1;
                }
                if b.get(k) == Some(&b'$') {
                    k += s[k..].find('\n')?;
                }
                if b.get(k) != Some(&b'\n') {
                    return None;
                }
                k += plus_line_after(&s[k..])?;
                continue;
            }
            c if c.is_ascii_whitespace() => return None,
            c if c >= 0x80 && s.is_char_boundary(k) && s[k..].starts_with(char::is_whitespace) => {
                return None;
            }
            _ => {}
        }
        k += 1;
    }
    None
}

/// An expression in `'…'`: the text between the quotes. It fails when the
/// text has a `{` or a `}`: HSPICE reads them as `[` and `]` also inside
/// quotes (`'{a}'` is the name `[a]`) and rejects the deck (golden
/// `brace_quoted_param`, `brace_quoted_elem`, `brace_quoted_fn`), as it
/// rejects `{...}` without quotes (golden `param_braces`). So the
/// statement fails, and it gives no value.
#[inline]
pub(super) fn unquote(i: LocatedSpan) -> IResult<LocatedSpan, Span> {
    let (rest, text) = quoted(i, '\'')?;
    if text.fragment().contains(['{', '}']) {
        return Err(nom::Err::Error(nom::error::Error::new(i, ErrorKind::Char)));
    }
    Ok((rest, text.into()))
}

#[inline]
pub(in crate::parser) fn value(i: LocatedSpan) -> IResult<LocatedSpan, ValueBuilder> {
    match i.fragment().as_bytes().first() {
        Some(b'\'') => {
            if let Ok((i, s)) = unquote.parse_complete(i) {
                return Ok((i, ValueBuilder::Expr(s)));
            }
        }
        // HSPICE also delimits expressions with double quotes: `size="2"`
        Some(b'"') => {
            if let Ok((i, s)) = dquote.parse_complete(i) {
                return Ok((i, ValueBuilder::Expr(s.into())));
            }
        }
        _ => {}
    }
    // (a number that a white space ends: `formula` stops there too)
    if let Ok((i_num, num)) = float_unit.parse_complete(i)
        && i_num
            .fragment()
            .as_bytes()
            .first()
            .is_none_or(|c| matches!(c, b' ' | b'\t' | b'\r' | b'\n'))
    {
        return Ok((i_num, ValueBuilder::Num(num)));
    }
    match (float_unit.parse_complete(i), formula.parse_complete(i)) {
        (Ok((i_num, num)), Ok((i_formula, formula))) => {
            // when the len of rest of formula is less than num
            // means there is a non-quote expression, like `2+2`
            if i_formula.len() < i_num.len() {
                Ok((i_formula, ValueBuilder::Expr(formula)))
            } else {
                Ok((i_num, ValueBuilder::Num(num)))
            }
        }
        (Ok((i_num, num)), Err(_)) => Ok((i_num, ValueBuilder::Num(num))),
        (Err(_), Ok((i_formula, formula))) => Ok((i_formula, ValueBuilder::Expr(formula))),
        (Err(e), Err(_)) => Err(e),
    }
}

/// The functions whose arguments can hold quotes, when the call is the whole
/// value: HSPICE runs `.param a=agauss(0,0,'2*p')` and `.param a=str('x')`, on
/// `.param`, `.subckt` and `X` lines. It rejects quotes in any other group, and
/// `2*agauss(0,0,'2')` and `agauss(0,0,'2')*2` (probes on P-2019.06).
const QUOTED_ARG_FUNCTIONS: [&str; 6] = ["agauss", "gauss", "aunif", "unif", "limit", "str"];

/// The length of the group in parentheses at the start of `s`, with its spaces,
/// its `+` lines and the quotes of its arguments (none in a nested group).
fn group_with_quotes(s: &str) -> Option<usize> {
    let b = s.as_bytes();
    let mut depth = 0_usize;
    let mut k = 0;
    while k < b.len() {
        match b[k] {
            b'(' => depth += 1,
            b')' => {
                depth -= 1;
                if depth == 0 {
                    return Some(k + 1);
                }
            }
            q @ (b'\'' | b'"') => {
                let close = s[k + 1..].find([q as char, '\n'])?;
                if depth > 1 || b[k + 1 + close] == b'\n' {
                    return None;
                }
                k += 1 + close;
            }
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

/// The value of a `key=value` parameter: see [`group_value`]. A list of numbers
/// (`TC=0,0`) is kept as one expression.
#[inline]
pub(in crate::parser) fn assigned_value(start: LocatedSpan) -> IResult<LocatedSpan, ValueBuilder> {
    let (mut i, mut v) = group_value(start)?;
    if matches!(v, ValueBuilder::Num(_)) {
        let mut list = false;
        while let Ok((j, _)) = (char(','), float_unit).parse_complete(i) {
            i = j;
            list = true;
        }
        if list {
            v = ValueBuilder::Expr(raw_span(start, i));
        }
    }
    Ok((i, v))
}

/// A value after a `=`: see [`value`] and [`assigned_formula`], and a call of
/// [`QUOTED_ARG_FUNCTIONS`].
#[inline]
pub(in crate::parser) fn group_value(start: LocatedSpan) -> IResult<LocatedSpan, ValueBuilder> {
    let (mut i, mut v) = match value(start) {
        Ok(ok) => ok,
        Err(e) if start.fragment().starts_with('(') => {
            let Ok((i, f)) = assigned_formula(start) else {
                return Err(e);
            };
            (i, ValueBuilder::Expr(f))
        }
        Err(e) => return Err(e),
    };
    // (HSPICE stops on `'max'(1u,2u)`)
    if matches!(v, ValueBuilder::Expr(_))
        && i.fragment().starts_with('(')
        && !start.fragment().starts_with(['\'', '"'])
    {
        if let Ok((j, f)) = assigned_formula(start) {
            i = j;
            v = ValueBuilder::Expr(f);
        }
        let word = &start.fragment()[..i.location_offset() - start.location_offset()];
        if i.fragment().starts_with('(')
            && QUOTED_ARG_FUNCTIONS
                .iter()
                .any(|f| word.eq_ignore_ascii_case(f))
            && let Some(len) = group_with_quotes(i.fragment())
            && !i.fragment()[len..].starts_with(|c| is_formula(c) || c == '(')
        {
            i = i.take_from(len);
            v = ValueBuilder::Expr(raw_span(start, i));
        }
    }
    Ok((i, v))
}
