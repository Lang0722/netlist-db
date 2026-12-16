// Single words: keys, names, file paths, quoted text, integers, and numbers
// with their scale factor or unit.
#pragma once

#include <cstddef>

#include "scan/cursor.h"

namespace spice {

// A key: letters, digits and `_`.
bool read_key(Cursor& c, Span& key);

// A name: letters, digits and `/_.+-*^:@%#[]<>!|~`, not starting with `*`
// (which starts a comment: `cload out gnd 1000f *output loading`). A `$`
// is a character of a name, but it starts a comment at the start of a word
// and after a word that starts with a digit: `M$1`, `q$a`, and `1u$ note`.
bool read_name(Cursor& c, Span& name);

// A number with its scale factor or unit (`1m`, `1meg`, `10pF`, `20db`).
// A number too large for a double (`1e999`) is not a number here: it is
// kept as written, as an expression.
bool read_number(Cursor& c, double& value);

// Digits, as a count.
bool read_integer(Cursor& c, std::size_t& value);

// The text between the quote `q` at `c` and the matching quote. The text
// can go on over `+` lines, but not past the end of the statement: a quote
// that is not closed is an error, instead of taking in the lines up to the
// next quote of the file.
bool read_quoted(Cursor& c, char q, Span& inside);

// A file path: the text in `'...'` or `"..."`, or else every character up
// to a white space.
bool read_path(Cursor& c, Span& path);

} // namespace spice
