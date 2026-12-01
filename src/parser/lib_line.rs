//! A `.lib` line: the call of a section of a library file, or the definition of
//! a section, which is skipped to its `.endl`.
use nom::{
    IResult, Input as _, Parser, branch::alt, combinator::map, combinator::opt, error::ErrorKind,
};

use super::tokens::{is_key, key, key_str, loss_sep, path_str, space1};
use crate::span::LocatedSpan;

/// Skips a `.lib <section>` definition (`i` is after `.lib `): up to and
/// including the `.endl` keyword of the first later line whose first token
/// (after spaces) is `.endl`, in any letter case. A `.endl` in a comment
/// or in a longer word (`.endlx`) does not end the section.
#[inline]
fn endlib(i: LocatedSpan) -> IResult<LocatedSpan, ()> {
    let s = i.fragment();
    let mut from = 0;
    while let Some(n) = s[from..].find('\n') {
        let line = from + n + 1;
        let text = s[line..].trim_start_matches([' ', '\t']);
        if let Some(rest) = text.strip_prefix('.')
            && rest
                .get(..4)
                .is_some_and(|k| k.eq_ignore_ascii_case("endl"))
            && !rest[4..].starts_with(is_key)
        {
            let end = s.len() - rest.len() + 4;
            return Ok((i.take_from(end), ()));
        }
        from = line;
    }
    Err(nom::Err::Error(nom::error::Error::new(
        i,
        ErrorKind::RegexpCapture,
    )))
}

/// The rest of a `.lib` line after its keyword: `Some((file, section))` for
/// the call of a section (the section in lowercase), `None` for the
/// definition of a section, which is skipped to its `.endl`.
pub(super) fn lib(i: LocatedSpan<'_>) -> IResult<LocatedSpan<'_>, Option<(&str, String)>> {
    alt((
        // include lib section (`.lib "file"tt` needs no space after the quote)
        map(
            (path_str, loss_sep, key_str),
            |(path_str, _, (section_str, _))| Some((path_str, section_str.to_lowercase())),
        ),
        // skip to `.endl`
        map((endlib, opt((space1, key))), |_| None),
    ))
    .parse_complete(i)
}
