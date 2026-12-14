// Scans at the level of lines: where a blank region, a line, or a statement
// with its `+` lines ends.
//
// These are plain loops over bytes. They are on the path of every
// statement, so each one reads its bytes once.
#pragma once

#include <cstddef>
#include <string_view>

#include "scan/cursor.h"
#include "text/chars.h"

namespace spice {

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

// Takes the first line off `text` and returns it, without its line break.
inline std::string_view take_line(std::string_view& text) {
    std::size_t len = line_len(text);
    std::string_view line = text.substr(0, len);
    text.remove_prefix(len < text.size() ? len + 1 : len);
    return line;
}

// The offset of the first line of `s`, after its first line break, whose
// text after spaces and tabs passes `test`, or kNotFound. `test` gets the
// rest of `s` from that text.
template <class Test>
std::size_t first_later_line(std::string_view s, Test test) {
    std::size_t newline = s.find('\n');
    while (newline != kNotFound) {
        std::size_t line = newline + 1;
        std::size_t text = s.find_first_not_of(" \t", line);
        if (text != kNotFound && test(s.substr(text))) return line;
        newline = s.find('\n', line);
    }
    return kNotFound;
}

// Whether `text`, a statement or the arguments of a function, has a `{` or
// a `}` outside its comments (`$ ...`, and `*` lines between `+` lines),
// also inside quotes.
bool has_braces(std::string_view text);

} // namespace spice
