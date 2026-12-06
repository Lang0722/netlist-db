//! Values: a number, an expression in quotes, or an expression without
//! quotes with its groups in parentheses, and the value after the `=` of
//! `key=value`, which reads more forms.
//!
//! # The forms
//!
//! A value ([`value`]) is a number with its scale (`1k`), an expression in
//! `'…'` or `"…"`, or an expression without quotes ([`formula`]): formula
//! characters, a `$` in a name, and groups in parentheses.
//!
//! After the `=` of `key=value` ([`group_value`]), a value can also be:
//! - an expression without quotes whose groups hold spaces
//!   ([`assigned_formula`]): `max(1k, 3k)`, `(1+2)*1k`;
//! - a call of one of [`QUOTED_ARG_FUNCTIONS`], whose arguments can hold
//!   quotes: `agauss(0,0,'2*p')`;
//! - a list of numbers ([`assigned_value`]): `tc=0,0`;
//! - a conditional value ([`conditional_end`]): parts joined by operators,
//!   with no space between them, `a>b?1:2`, `a>b?1:c>d?2:3`, `(a>b)?1u:2u`,
//!   `a<=b&&!c`. A part is any number of `!`, then an expression without
//!   quotes that a `:` ends ([`unquoted_len`]), which is not only signs and
//!   arithmetic operators and does not start with `*`. An operator is `?`,
//!   the `:` of an open `?`, a comparison (`<`, `>`, `<=`, `>=`, `==`,
//!   `!=`), `&&` or `||` ([`cond_operator`]). A lone `=` is not one: it
//!   starts the next `key=value`. The part between a `?` and its `:` (the
//!   `?` part) holds no comparison, `&&` or `||` outside parentheses.
//!
//! HSPICE P-2019.06 reads these values on `.param`, `.subckt` and `X`
//! lines (the decks of `scripts/hspice_kit/unquoted_ternary/`: `ut_nospace`,
//! `ut_compare_ops`, `ut2_logic_nospace`, `ut2_paren_nospace`,
//! `ut2_nested_else`, `ut2_subckt_nospace`). The parser reads them after
//! the `=` of every `key=value`, and `.option` and `.model` lines keep them
//! by choice (HSPICE was not asked about these two). An element line other
//! than `X` rejects most of them: see "Element lines".
//!
//! HSPICE rejects a comparison in the `?` part ("Undefined parameter or
//! function definition "a<b""): `y=a<b?c>d:6` and `y=a<b?c>d?4k:5k:6k`
//! (decks `ut3_then_compare`, `ut2_nested_nospace`). It reads a
//! conditional there with no comparison, and a comparison in parentheses:
//! `y=a<b?c?4k:5k:6k`, `y=a<b?(c>d?4k:5k):6k` (`ut3_then_nested_q`,
//! `ut2_nested_then_paren`). The `:` part can hold either
//! (`x=a>b?1k:c<d?2k:3k`, `ut2_nested_else`). `&&` and `||` in the `?` part
//! follow the comparisons by choice. The parser reads the value up to the
//! first `?` (`a<b`), and the statement fails on the text after it (see
//! "Errors").
//!
//! # Where a value ends
//!
//! At the first character that its form does not read: a space, a `,`, a
//! lone `=`, a quote that starts no quoted form, a `$` after a number (a
//! comment, decks `cm_dollar_*`), or the end of the line. A group in
//! parentheses closes on its line, except in [`formula`], where it goes on
//! on the next `+` line. A conditional value ends after the last part that
//! no operator follows, so a `key=value` can follow it
//! (`ut2_then_key_nospace`).
//!
//! # A space before an operator
//!
//! A value without quotes ends at a space outside parentheses, also a
//! conditional value. Spaces around the `=` of `key=value` do not count
//! (`.param x = a<b?1k:2k`, `ut2_space_around_eq`), and a group in
//! parentheses can hold spaces (`(a < b)` is one part). After the space,
//! HSPICE rejects the deck ("syntax error") when the text starts with an
//! operator of a conditional value: `?`, `:`, `<`, `>`, `<=`, `>=`, `==`,
//! `&&`, `||`, or a `!` that no `=` follows. So `.param x = a > b ? 1k :
//! 2k`, `.param x=a>b ? 1k : 2k`, `.param y = (a < b) ? 3k : 4k` and
//! `.param z = c >= d` are errors, also on `.subckt` and `X` lines (decks
//! `ut_space_qc`, `ut_space_all`, `ut_logic_ops`, `ut_nested`,
//! `ut_paren_cond`, `ut_then_key`, `ut_subckt_x`, `ut_eq_sep`,
//! `ut_arith_space`, `ut_plus_line`, `ut2_ge_space`, `ut3_le_space`,
//! `ut3_and_space`, `ut3_or_space`, `ut3_not_space`, `ut3_colon_space`,
//! `ut3_x_space`). Other text after the space is not an error: ` * 2` is a
//! comment (`.param b = a * 2` gives `a`, golden `unquoted_space_val`),
//! and `.param z = c != d` gives `z` the value `c` (`ut3_ne_space`). A
//! space can stand only inside parentheses: `a>b?(c * 2):d`.
//!
//! The parser gives this error as the one of a text that it cannot place:
//! the value ends at the space, and no item starts with an operator: no
//! key starts with `<` or `>`, `?`, `&` and `=` are not characters of a
//! name, and a word such as `:`, `!` or `||` is a key only before a `=`.
//! So the statement fails with "text after the end of the statement", and
//! it gives no value. A `!=` after a space reads as a parameter named `!`,
//! as before. `.model` lines read their items as `X` lines do, and a
//! `.option` item does not start with `<`, `>`, `!`, `|` or `:`, so both
//! give the same error, by choice.
//!
//! # Element lines
//!
//! On an element line other than `X`, HSPICE reads a conditional value
//! without quotes as one word. A word that starts with a number is that
//! number: `w=2<3`, `w=2>3` and `w=2?3:4` on an `M` line give 2, and
//! `r=2k<3k?4k:5k` and `r=6k>1k` on an R line give 2k and 6k (decks
//! `f24_hx_53`, `f24_hx_54`, `f24_hx_59`, `ut3_r_number`). Any other word
//! is a name that is not defined, and HSPICE stops: `rx 1 0 r=a<b?1k:2k`,
//! `w=k?j:1` and `w=(k>j)?j:k` on an `M` line give "Undefined parameter or
//! function definition "a<b?1k:2k"" (and `"k?j:1"`, `"k>j"`), decks
//! `ut2_r_key`, `f24_hx_60` and `ut2_m_names_paren`.
//!
//! The parser reads the value as on other lines, then the element line
//! checks it: a value with an operator outside parentheses and no quotes
//! becomes the number at its start ([`crate::instance::plain_word`]), or
//! else the line fails with "text after the end of the statement" at the
//! operator, and it gives no element. R and `M` lines were probed. C, L,
//! V, I, E, F, G, H, D, Q and K lines, and the lines of other letters,
//! follow by choice. A value in quotes, or with the operators inside
//! parentheses (`r=(a<b?1k:2k)`, read before the conditional values), is
//! not checked.
//!
//! # Errors
//!
//! A text that is not one conditional value as a whole (a `?` with no `:`,
//! an operator with no part after it, a comparison in a `?` part, a quoted
//! part, a part on the next `+` line) gives its longest beginning that is
//! one (`a>b` of `a>b?1`, `a<b` of `a<b?c>d:6`), else the value of the
//! other forms (`a`). The statement cannot place the text after it, which
//! is the error "text after the end of the statement". A `{` or a `}` in
//! quotes is an error too (see [`unquote`]).
use super::super::lines::plus_line_after;
use super::words::{dquote, float_unit, is_formula, quoted};
use super::{past, raw_span};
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
/// characters and `( ... )` groups that close on the line (see
/// [`unquoted_len`]). Unlike in [`formula`], a group here can hold spaces and
/// can start the value: HSPICE reads `.param p=max(1k, 3k)`, `w=(3k)` and
/// `(1+2)*1k`, on `.param`, `.subckt`, `.model`, `X` and `M` lines (probes on
/// P-2019.06). A quote in a group is rejected there: "the argument "3*1k" of
/// function "max(1k," cannot use quotation marks", except in the calls of
/// [`QUOTED_ARG_FUNCTIONS`]. No `(` of a source function comes here, because
/// it has no `=` before it.
pub(super) fn assigned_formula(i: LocatedSpan) -> IResult<LocatedSpan, Span> {
    let s: &str = i.fragment();
    // a `*` starts an inline comment
    let end = if s.starts_with('*') {
        0
    } else {
        unquoted_len(s, Colon::InValue)
    };
    if end == 0 {
        Err(nom::Err::Error(nom::error::Error::new(
            i,
            ErrorKind::TakeWhile1,
        )))
    } else {
        Ok((i.take_from(end), i.take(end).into()))
    }
}

/// What a `:` is to [`unquoted_len`]
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Colon {
    /// A character of the value (`a:b`)
    InValue,
    /// The end of the text: in a part of a conditional value, a `:` is an
    /// operator
    Ends,
}

/// The length of the expression without quotes at the start of `s`: formula
/// characters, a `$` in a name (see [`dollar_in_name`]), and `( ... )` groups
/// that close on the line (see [`balanced_group`]). A `:` is in it or ends
/// it, as `colon` says.
#[inline]
fn unquoted_len(s: &str, colon: Colon) -> usize {
    let (mut end, mut named) = (0, 0);
    while let Some(c) = s[end..].chars().next() {
        if c == '$' && dollar_in_name(s, named, end) {
            end += 1;
            named = end;
        } else if c == ':' && colon == Colon::Ends {
            break;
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
    end
}

/// An operator of a conditional value (see the module doc)
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum CondOp {
    /// `?`
    Question,
    /// the `:` of an open `?`
    Colon,
    /// a comparison, `&&` or `||`
    Binary,
}

/// The operator of a conditional value at the start of `b`, and its length:
/// the table of the operators. A `:` is one only while a `?` is open
/// (`question_open`). The longest operator wins (`<=` before `<`).
#[inline]
fn cond_operator(b: &[u8], question_open: bool) -> Option<(CondOp, usize)> {
    match (b.first()?, b.get(1)) {
        (b'?', _) => Some((CondOp::Question, 1)),
        (b':', _) if question_open => Some((CondOp::Colon, 1)),
        (b'<' | b'>' | b'=' | b'!', Some(b'=')) | (b'&', Some(b'&')) | (b'|', Some(b'|')) => {
            Some((CondOp::Binary, 2))
        }
        (b'<' | b'>', _) => Some((CondOp::Binary, 1)),
        _ => None,
    }
}

/// Whether the text after a value, `s`, starts with an operator of a
/// conditional value: the one test that a value without one pays.
#[inline]
fn continues_as_condition(s: &str) -> bool {
    cond_operator(s.as_bytes(), false).is_some()
}

/// A part of a conditional value (see the module doc)
#[derive(Debug, Clone, Copy)]
struct Part {
    len: usize,
    /// it starts with `!`
    negated: bool,
}

/// The part of a conditional value at the start of `s` (see the module
/// doc): `!`s, then an expression without quotes that a `:` ends. `None`
/// when there is none: no formula character, no group, only signs and
/// arithmetic operators (`a>-` has no part after `>`), or a `*` first (a
/// comment).
fn cond_part(s: &str) -> Option<Part> {
    let b = s.as_bytes();
    let mut at = 0;
    // (the `!` of `!=` is an operator)
    while b.get(at) == Some(&b'!') && b.get(at + 1) != Some(&b'=') {
        at += 1;
    }
    let body = &s[at..];
    let end = unquoted_len(body, Colon::Ends);
    let operand = body[..end].contains(|c: char| !"+-*/^".contains(c));
    (operand && !body.starts_with('*')).then_some(Part {
        len: at + end,
        negated: at > 0,
    })
}

/// How the first part of a conditional value is read
#[derive(Debug, Clone, Copy)]
enum FirstPart {
    /// By the conditional reader, at the start of the text: a value that
    /// starts with `!`, or the value of an `M` line that starts with `(`.
    Read,
    /// By the reader of plain values ([`plain_group_value`]): it ends at
    /// this byte.
    EndsAt(usize),
}

/// The reading of a conditional value, one operator and the part after it
/// at a time (see the module doc)
struct CondScan<'s> {
    s: &'s str,
    /// The end of the last part read
    at: usize,
    /// The number of `?` with no `:` yet
    open: usize,
    /// An operator or a `!` was read
    has_operator: bool,
    /// The end of the longest text read that is a conditional value: it
    /// has an operator and no open `?`
    end: Option<usize>,
}

impl<'s> CondScan<'s> {
    /// The scan of `s` after its first part, read as `first` says. `None`
    /// when there is no first part, or when it holds a quote or a line
    /// break.
    fn first_part(s: &'s str, first: FirstPart) -> Option<Self> {
        let mut scan = CondScan {
            s,
            at: 0,
            open: 0,
            has_operator: false,
            end: None,
        };
        match first {
            FirstPart::Read => {
                let part = cond_part(s)?;
                scan.at = part.len;
                scan.has_operator = part.negated;
                scan.note_end();
            }
            FirstPart::EndsAt(end) => {
                if s[..end].contains(['\'', '"', '\n']) {
                    return None;
                }
                scan.at = end;
            }
        }
        Some(scan)
    }

    /// Reads the operator right after the last part and the part right
    /// after it. False when there are not both, and then nothing is read.
    fn step(&mut self) -> bool {
        let b = self.s.as_bytes();
        let Some((op, len)) = cond_operator(&b[self.at..], self.open > 0) else {
            return false;
        };
        // (a `?` part holds no comparison: see the module doc)
        if op == CondOp::Binary && self.open > 0 {
            return false;
        }
        let from = self.at + len;
        let Some(part) = cond_part(&self.s[from..]) else {
            return false;
        };
        match op {
            CondOp::Question => self.open += 1,
            CondOp::Colon => self.open -= 1,
            CondOp::Binary => {}
        }
        self.at = from + part.len;
        self.has_operator = true;
        self.note_end();
        true
    }

    /// Keeps the end of the text read so far when it is a conditional value
    fn note_end(&mut self) {
        if self.has_operator && self.open == 0 {
            self.end = Some(self.at);
        }
    }
}

/// The end of the conditional value at the start of `s` (see the module
/// doc), whose first part is read as `first` says: the longest beginning
/// of `s` that is one. `None` when no beginning of `s` that is longer than
/// the first part is a conditional value.
fn conditional_end(s: &str, first: FirstPart) -> Option<usize> {
    let mut scan = CondScan::first_part(s, first)?;
    while scan.step() {}
    scan.end
}

/// The byte of the first operator of a conditional value outside
/// parentheses in `text`, a value without quotes that [`group_value`]
/// read. Only the reader of conditional values reads such a character
/// there. `None` when there is none, as in `(a>b?1:2)*3`.
pub(in crate::parser) fn conditional_operator_at(text: &str) -> Option<usize> {
    let mut depth = 0_usize;
    for (at, c) in text.bytes().enumerate() {
        match c {
            b'(' => depth += 1,
            b')' => depth = depth.saturating_sub(1),
            b'?' | b'<' | b'>' | b'!' | b'&' | b'|' | b'=' if depth == 0 => return Some(at),
            _ => {}
        }
    }
    None
}

/// The conditional value at the start of `start` (see the module doc), when
/// it has an operator outside parentheses: `(a>b)?1u:2u`, `!a`. It fails
/// for a value with no operator, such as `(2u + 3u)`.
pub(in crate::parser) fn conditional_value(
    start: LocatedSpan,
) -> IResult<LocatedSpan, ValueBuilder> {
    match conditional_end(start.fragment(), FirstPart::Read) {
        Some(end) => Ok((past(start, end), ValueBuilder::Expr(start.take(end).into()))),
        None => Err(nom::Err::Error(nom::error::Error::new(
            start,
            ErrorKind::Verify,
        ))),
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

/// A value after a `=`: see [`value`] and [`assigned_formula`], a call of
/// [`QUOTED_ARG_FUNCTIONS`], and a conditional value (see the module doc).
#[inline]
pub(in crate::parser) fn group_value(start: LocatedSpan) -> IResult<LocatedSpan, ValueBuilder> {
    let (i, v) = match plain_group_value(start) {
        Ok(ok) => ok,
        Err(e) if start.fragment().starts_with('!') => {
            return conditional_value(start).map_err(|_| e);
        }
        Err(e) => return Err(e),
    };
    let first = FirstPart::EndsAt(i.location_offset() - start.location_offset());
    if continues_as_condition(i.fragment())
        && let Some(end) = conditional_end(start.fragment(), first)
    {
        return Ok((past(start, end), ValueBuilder::Expr(start.take(end).into())));
    }
    Ok((i, v))
}

/// [`group_value`] without conditional values
fn plain_group_value(start: LocatedSpan) -> IResult<LocatedSpan, ValueBuilder> {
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

#[cfg(test)]
mod tests;
