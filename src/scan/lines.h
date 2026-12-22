// Where a blank region, a line, or a statement with its `+` lines ends. On
// the path of every statement: each scan reads its bytes once.
#pragma once

#include <cstddef>
#include <string_view>

#include "scan/cursor.h"
#include "text/chars.h"

namespace spice {

// What a line is, by its first character after the spaces
enum class LineKind {
    Blank,
    Comment,   // `*` or `$`
    Plus,      // goes on with the statement before it
    Statement, // starts one
};
LineKind line_kind(std::string_view line);

// The start of the line where the statement that holds byte `at` of `text`
// starts: the lines before a `+` line up to it, past blank and comment lines
std::size_t statement_start(std::string_view text, std::size_t at);

// The end of the last line of the statement that starts at `start`, a line
// start of `text`, without the line break
std::size_t statement_end(std::string_view text, std::size_t start);

// Moves over spaces, comments (`*` or `$` to the end of the line) and line
// ends. `+` lines with only spaces and a comment (`+ $Y=0.2`, as extraction
// tools write) are passed over too.
void skip_blank(Cursor& c);

// Whether only spaces and comments follow `c` up to the next statement.
// `next` is set after them: the next statement, or the text the statement
// did not read (on its line or a `+` line).
bool statement_ends(const Cursor& c, Cursor& next);

// Moves to the line after the rest of this line and every `+` line of the
// statement (with the empty and comment lines between them).
void skip_statement(Cursor& c);

// From the start of a line to the first line that is not empty and not a
// comment, after its spaces. Unlike `skip_blank`, it stops at every `+` line.
void skip_comment_lines(Cursor& c);

// `s` starts at a line end. The length up to the text of the next `+` line of
// the statement (after its `+` and spaces), past blank and comment lines;
// kNotFound when the statement ends first.
std::size_t plus_line_after(std::string_view s);

// Without the line break
inline std::size_t line_len(std::string_view s) {
    std::size_t n = s.find('\n');
    return n == kNotFound ? s.size() : n;
}

// Before the line break
inline Cursor line_end(Cursor c) {
    c.skip(line_len(c.rest()));
    return c;
}

// Takes the first line off `text`, returned without its line break
inline std::string_view take_line(std::string_view& text) {
    std::size_t len = line_len(text);
    std::string_view line = text.substr(0, len);
    text.remove_prefix(len < text.size() ? len + 1 : len);
    return line;
}

// The offset of the first line after the first line break of `s` whose text
// after spaces and tabs passes `test` (given the rest of `s`), or kNotFound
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

// A `{` or `}` in a statement or function arguments, also inside quotes, but
// not in comments (`$ ...`, `*` lines between `+` lines)
bool has_braces(std::string_view text);

} // namespace spice
