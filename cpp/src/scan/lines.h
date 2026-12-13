// Scans at the level of lines: where a blank region, a line, or a statement
// with its `+` lines ends.
//
// These are plain loops over bytes. They are on the path of every
// statement, so each one reads its bytes once.
#pragma once

#include <cstddef>
#include <string_view>

#include "scan/cursor.h"

namespace spice {

constexpr std::size_t kNotFound = std::string_view::npos;

// Moves over spaces, comments (from `*` or `$` to the end of the line) and
// line ends, any number of them. After a line end, `+` lines with only
// spaces and a comment (`+ $Y=0.2`, as extraction tools write) are passed
// over too.
void skip_blank(Cursor& c);

// Whether the statement that stopped at `c` used all of its text: only
// spaces and comments follow up to the next statement. `next` is set to
// the place after those spaces, comments and empty lines: the start of the
// next statement, or the text that the statement did not read (on its line
// or on a `+` line).
bool statement_ends(const Cursor& c, Cursor& next);

// Moves to the start of the line after the statement at `c`: after the
// rest of the line and every `+` line of the statement (with the empty
// lines and comment lines between them).
void skip_statement(Cursor& c);

// Moves `c`, at the start of a line, to the first line that is not empty
// and not a comment line, after its spaces. Unlike `skip_blank`, it stops
// at every `+` line.
void skip_comment_lines(Cursor& c);

// `s` starts at a line end. The length of the text up to the text of the
// next `+` line of the statement, after its `+` and its spaces. Blank lines
// and comment lines before it are passed over. kNotFound when the
// statement ends first.
std::size_t plus_line_after(std::string_view s);

// The length of the rest of the line of `s`, without its line break.
inline std::size_t line_len(std::string_view s) {
    std::size_t n = s.find('\n');
    return n == kNotFound ? s.size() : n;
}

// The end of the line of `c` (before its line break).
inline Cursor line_end(Cursor c) {
    c.skip(line_len(c.rest));
    return c;
}

} // namespace spice
