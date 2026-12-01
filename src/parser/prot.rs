//! Where the text of a `.prot` region ends: at its `.unprot` line. The main
//! parse and the scan of blocks both pass over such text this way.
use nom::{Input as _, Parser};

use super::command_names::canonical_cmd;
use super::lines::{line_end, skip_blank, skip_statement};
use super::tokens::{is_key, key_str, space1};
use crate::{
    err::{ParseError, ParseErrorInner},
    span::LocatedSpan,
};

/// The offset of the first line after the first newline of `s` that starts,
/// after spaces, with `.unprot` or one of its short forms (in any letter case).
/// The lines before it are not parsed, so their text can be anything.
fn unprot_line(s: &str) -> Option<usize> {
    let mut from = 0;
    while let Some(n) = s[from..].find('\n') {
        let line = from + n + 1;
        let text = s[line..].trim_start_matches([' ', '\t']);
        if let Some(cmd) = text.strip_prefix('.') {
            let end = cmd.find(|c: char| !is_key(c)).unwrap_or(cmd.len());
            if canonical_cmd(&cmd[..end].to_ascii_lowercase()) == "unprot" {
                return Some(line);
            }
        }
        from = line;
    }
    None
}

/// The end of a protected region whose `.prot` line is at `i` (after the
/// `.prot` keyword): see [`unprot_line`]. Returns the input after that logical
/// line, and the number of that line. `None` when no line ends the region.
pub(super) fn unprot(i: LocatedSpan<'_>) -> Option<(LocatedSpan<'_>, u32)> {
    let s = i.fragment();
    let line = unprot_line(s)?;
    let at = i.take_from(s.len() - s[line..].trim_start_matches([' ', '\t']).len());
    let last = at.location_line();
    Some((skip_blank(skip_statement(at)), last))
}

/// `.prot freelib` (or `.protect freelib`) starts a block encrypted for HSPICE,
/// which only HSPICE can read: it is skipped up to `.unprot`, with a warning.
/// With no `.unprot`, the block takes the rest of the file, and this is an error.
/// (A plain `.prot` block is not encrypted; it is parsed as usual.) `i` is
/// after the keyword. Returns the input after the block, and the report.
pub(super) fn encrypted_block(i: LocatedSpan) -> Option<(LocatedSpan, ParseError)> {
    let (rest, (_, (word, _))) = (space1, key_str).parse_complete(i).ok()?;
    if !word.eq_ignore_ascii_case("freelib") {
        return None;
    }
    let rest = line_end(rest);
    let text: &str = rest.fragment();
    let Some(line) = unprot_line(text) else {
        let report = ParseErrorInner::MissingUnprot.record(i);
        return Some((rest.take_from(text.len()), report));
    };
    // stop at the newline before `.unprot`, which is then parsed as usual
    let end = line - 1;
    let lines = text[..end].matches('\n').count();
    Some((
        rest.take_from(end),
        ParseErrorInner::Encrypted { lines }.record(i),
    ))
}
