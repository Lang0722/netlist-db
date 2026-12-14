// The separators between the words of a statement: spaces, `+` lines (with
// the comment lines and blank lines before them), and the `(`, `)` and `,`
// that some lists also read as separators.
#pragma once

#include <string_view>

#include "scan/cursor.h"
#include "text/chars.h"

namespace spice {

// The number of spaces, tabs and CRs at the start of `s`.
inline std::size_t spaces_len(std::string_view s) { return after_spaces(s, 0); }

// Moves over spaces and tabs (and CRs), not line breaks. Never fails.
void skip_spaces(Cursor& c);

// At least one space.
bool read_spaces(Cursor& c);

// A line break inside a statement: the next line starts with `+`. Moves to
// the text after the `+` and its spaces. (Lines that end with `\` were
// joined when the file was read.)
bool read_continuation(Cursor& c);

// Between the items of a line: a `+` line, else spaces.
bool read_item_sep(Cursor& c);

// Spaces, or a `+` line with the comments and line breaks before it. Never
// fails: the separator can be empty.
void skip_optional_sep(Cursor& c);

// Between the names of a node list: white space, a `+` line, or `(`, `)`
// and `,`, which HSPICE also reads as delimiters there:
// `X1 (a b) sub`, `E1 o 0 (p,n) 1`.
bool read_node_sep(Cursor& c);

// `read_node_sep` for the words of a MOSFET line. It stops at a `+` with
// no word right after it, because such a `+` is a word there: `1u + 2u`.
bool read_mos_sep(Cursor& c);

// Between the items of a `.param` or `.option` statement: white space, a
// `+` line, or `,` (`.param a=1u,b=2u`).
bool read_list_sep(Cursor& c);

// The `,` that can end a `.param` or `.option` statement.
bool read_trailing_commas(Cursor& c);

// The `)` that closes a list of nodes in parentheses, as in `V1 (a 0) 1`.
// The white space after it is left for the next separator.
bool read_close_parens(Cursor& c);

// The `)` (or `,`) that closes a node or parameter list, as in
// `X2 a b sub (w=1 l=2)`.
bool read_trailing_delims(Cursor& c);

// The separator after the `=` of `key=value`: spaces, or, when only spaces
// and a `$` comment follow on the line, the line end and the `+` of the
// next line. HSPICE reads `r1 1 0 r=` / `+ 5k` as `r=5k`. Never fails.
void skip_eq_sep(Cursor& c);

// The text from `from` up to `to`, without the spaces around it.
Span trimmed_span_between(const Cursor& from, const Cursor& to);

// A separator between items, and then what `read` reads: spaces, or else a
// `+` line.
template <class Reader>
bool read_after_sep(Cursor& c, Reader read) {
    Cursor after = c;
    if (read_spaces(after) && read(after)) {
        c = after;
        return true;
    }
    after = c;
    if (read_continuation(after) && read(after)) {
        c = after;
        return true;
    }
    return false;
}

} // namespace spice
