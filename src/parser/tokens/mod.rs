//! The words of a netlist and the separators between them. The kinds live in
//! their own modules (separators, single words, values, items of several
//! words); this module gives them to the rest of the parser, with the
//! helpers that they all use.
mod assignments;
mod separators;
mod values;
mod words;

pub(super) use assignments::{
    ParamItem, equal, key_value, key_value_str, option, param_item, ports_params, token, v,
};
pub(crate) use separators::space;
pub(super) use separators::{
    close_parens, item_sep, list_sep, loss_sep, mos_sep, multiline_sep, node_sep, space1,
    trailing_commas, trailing_delims,
};
pub(crate) use values::is_formula_text;
pub(super) use values::{
    assigned_value, conditional_operator_at, conditional_value, group_value, value,
};
pub(super) use words::{
    float_unit, integer, is_key, key, key_str, name, name_char, path, path_str,
};
pub(crate) use words::{is_number_list, name_str, number_prefix};

use crate::span::{LocatedSpan, Span};
use nom::Parser;

/// `i` after its first `n` bytes, which hold no line break: as `i.take_from(n)`,
/// with no count of the line breaks. It is on the path of every word.
#[inline]
fn past(i: LocatedSpan<'_>, n: usize) -> LocatedSpan<'_> {
    // The line number stays the same, so the skipped bytes hold no line break.
    debug_assert!(!i.fragment().as_bytes()[..n].contains(&b'\n'));
    // SAFETY: the offset and the line are those of the rest of the same text.
    unsafe {
        LocatedSpan::new_from_raw_offset(
            i.location_offset() + n,
            i.location_line(),
            &i.fragment()[n..],
            (),
        )
    }
}

pub(super) trait MyParser<'a, T>:
    Parser<LocatedSpan<'a>, Output = T, Error = nom::error::Error<LocatedSpan<'a>>>
{
}

impl<'a, T, P> MyParser<'a, T> for P where
    P: Parser<LocatedSpan<'a>, Output = T, Error = nom::error::Error<LocatedSpan<'a>>>
{
}

/// The text of `span`, which was parsed from `base` (or from input after it)
pub(super) fn span_text<'a>(base: LocatedSpan<'a>, span: Span) -> &'a str {
    let offset = base.location_offset();
    let fragment: &'a str = base.fragment();
    &fragment[span.start - offset..span.end() - offset]
}

/// The text from `start` to `end`, without the spaces around it
pub(super) fn raw_span(start: LocatedSpan, end: LocatedSpan) -> Span {
    raw_text(start, end.location_offset() - start.location_offset())
}

/// The first `len` bytes of `start`, without the spaces around them. The
/// text may hold line breaks, and they are not counted: the rest of a file
/// after `.alter` is read here once for each `.alter` line.
pub(super) fn raw_text(start: LocatedSpan, len: usize) -> Span {
    let text = &start.fragment()[..len];
    let lead = text.len() - text.trim_start_matches([' ', '\t']).len();
    let begin = start.location_offset() + lead;
    // (the rest of a file after `.alter` can pass 4 GiB)
    let len = Span::capped_len(text[lead..].trim_end());
    Span::new(begin, begin + len, start.location_line())
}
