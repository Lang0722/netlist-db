//! Scans at the level of lines: where a blank region, a line, a logical line
//! (a statement with its `+` lines) or the text after a line break ends,
//! and the words that a scan of lines looks for ([`strip_prefix_ci`]).
//!
//! These are byte scans on the path of every statement: each one reads the
//! bytes once, without a parser combinator.
use nom::{IResult, Input as _};

use crate::{
    err::{Failure, ParseErrorInner},
    span::LocatedSpan,
};

/// Spaces (` `, tab, CR), comments (from `*` or `$` to the end of the line)
/// and line ends, any number of them. After a line end, `+` lines with
/// only spaces and a comment (`+ $Y=0.2`, as extraction tools write), each
/// ended by a line end or by the end of the input, are passed over too,
/// any number of them. Never fails; returns the rest and the text passed
/// over.
///
/// A scan of the bytes: it is on the path of every statement end. It
/// reads as the parser `many0((space, opt(comment), opt(('\n',
/// many0((space, '+', space, opt(comment), '\n' | eof))))))`, where
/// `comment` is `('*' | '$')` and the rest of the line.
#[inline]
pub(super) fn comment_space_newline(i: LocatedSpan) -> IResult<LocatedSpan, LocatedSpan> {
    let b = i.fragment().as_bytes();
    let skip_space = |mut k: usize| {
        while b.get(k).is_some_and(|c| matches!(c, b' ' | b'\t' | b'\r')) {
            k += 1;
        }
        k
    };
    // from a `*` or `$` to the line end (or the end of the input)
    let skip_comment = |k: usize| match b.get(k) {
        Some(b'*' | b'$') => b[k..]
            .iter()
            .position(|&c| c == b'\n')
            .map_or(b.len(), |n| k + n),
        _ => k,
    };
    let mut k = 0;
    loop {
        k = skip_comment(skip_space(k));
        if b.get(k) != Some(&b'\n') {
            break;
        }
        k += 1;
        // comment-only `+` lines, each with its line end (or the end of
        // the input)
        loop {
            let j = skip_space(k);
            if b.get(j) != Some(&b'+') {
                break;
            }
            let j = skip_comment(skip_space(j + 1));
            match b.get(j) {
                Some(b'\n') => k = j + 1,
                None => k = j,
                Some(_) => break,
            }
        }
    }
    let (rest, taken) = i.take_split(k);
    Ok((rest, taken))
}

/// Skips spaces, comments and empty lines (never fails).
#[inline]
pub(super) fn skip_blank(i: LocatedSpan<'_>) -> LocatedSpan<'_> {
    comment_space_newline(i).map_or(i, |(i, _)| i)
}

/// Checks that only spaces and comments follow `i` up to the next logical
/// line, so the statement that stopped at `i` used all of its text. Returns
/// the input after those spaces, comments and empty lines: the start of the
/// next statement. Text on the same line or on a `+` continuation line is
/// `TrailingText`.
pub(super) fn statement_end(i: LocatedSpan<'_>) -> Result<LocatedSpan<'_>, Failure> {
    let next = skip_blank(i);
    let at_end = next.is_empty() || {
        let skipped = &i.fragment()[..next.location_offset() - i.location_offset()];
        // `next` must be on a new line, and that line must not continue
        // this statement.
        let new_line = skipped.contains('\n') || i.get_column() == 1;
        new_line && !next.fragment().starts_with('+')
    };
    if at_end {
        Ok(next)
    } else {
        // (the error is about the text that is left)
        Err(Failure::at(ParseErrorInner::TrailingText, next))
    }
}

/// Skips the rest of the logical line at `i`: the rest of the current line
/// and every `+` continuation line after it. Empty lines and comment lines
/// between continuation lines are skipped too, as `multiline_sep` does.
/// Returns the input at the start of the next line.
pub(super) fn skip_statement(i: LocatedSpan<'_>) -> LocatedSpan<'_> {
    let bytes = i.fragment().as_bytes();
    let next_line = |from: usize| {
        bytes[from..]
            .iter()
            .position(|&c| c == b'\n')
            .map(|p| from + p + 1)
    };
    let mut line_end = next_line(0);
    // `line_end` is the start of the line after the current logical line.
    while let Some(end) = line_end {
        let mut j = end;
        loop {
            while j < bytes.len() && matches!(bytes[j], b' ' | b'\t' | b'\r') {
                j += 1;
            }
            match bytes.get(j) {
                // continuation line: it belongs to this statement
                Some(b'+') => {
                    line_end = next_line(j);
                    break;
                }
                // empty or comment line: look further
                Some(b'\n') => j += 1,
                Some(b'*' | b'$') => match next_line(j) {
                    Some(k) => j = k,
                    None => return i.take_from(end),
                },
                _ => return i.take_from(end),
            }
        }
    }
    i.take_from(bytes.len())
}

/// The first line at or after `i` (at the start of a line) that is not
/// empty and not a `*` or `$` comment line, after its spaces. Unlike
/// `skip_blank`, it stops at every `+` line, also at a `+` line with only
/// a comment.
pub(super) fn skip_comment_lines(i: LocatedSpan<'_>) -> LocatedSpan<'_> {
    let b = i.fragment().as_bytes();
    let mut k = 0;
    loop {
        while b.get(k).is_some_and(|c| matches!(c, b' ' | b'\t' | b'\r')) {
            k += 1;
        }
        match b.get(k) {
            Some(b'*' | b'$' | b'\n') => match b[k..].iter().position(|&c| c == b'\n') {
                Some(n) => k += n + 1,
                None => return i.take_from(b.len()),
            },
            _ => return i.take_from(k),
        }
    }
}

/// The length of the text at the start of `s`, which starts at a line end,
/// up to the text of the next `+` line of the statement, after its `+` and
/// its spaces. Blank lines and `*` and `$` comment lines before it are
/// passed over, as [`comment_space_newline`] does. `None` when the
/// statement ends first: the next line that is not blank and not a comment
/// line is not a `+` line, or the input ends.
pub(super) fn plus_line_after(s: &str) -> Option<usize> {
    let b = s.as_bytes();
    let mut k = 0;
    while b.get(k) == Some(&b'\n') {
        k += 1;
        while matches!(b.get(k), Some(b' ' | b'\t' | b'\r')) {
            k += 1;
        }
        match b.get(k) {
            Some(b'+') => {
                k += 1;
                while matches!(b.get(k), Some(b' ' | b'\t' | b'\r')) {
                    k += 1;
                }
                return Some(k);
            }
            Some(b'*' | b'$') => k += s[k..].find('\n')?,
            Some(b'\n') => {}
            _ => return None,
        }
    }
    None
}

/// `s` after `prefix`, when `s` starts with `prefix` in any ASCII letter
/// case. (Whether a word ends there is the test `!rest.starts_with(is_key)`
/// of `tokens::is_key`.)
#[inline]
pub(super) fn strip_prefix_ci<'a>(s: &'a str, prefix: &str) -> Option<&'a str> {
    let head = s.get(..prefix.len())?;
    head.eq_ignore_ascii_case(prefix)
        .then(|| &s[prefix.len()..])
}

/// The end of the line of `i` (before its newline)
#[inline]
pub(super) fn line_end(i: LocatedSpan) -> LocatedSpan {
    let n = i.fragment().find('\n').unwrap_or(i.fragment().len());
    i.take_from(n)
}
