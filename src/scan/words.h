// Single words: keys, names, file paths, quoted text, integers, and numbers
// with their scale factor or unit.
#pragma once

#include <cstddef>
#include <string>

#include "scan/cursor.h"

namespace spice {

// Letters, digits and `_`
bool read_key(Cursor& c, Span& key);

// `.` and the name of a dot command: `command` is its full name in lower case
// (`.SUB` gives `subckt`: text/command_names.h)
bool read_command(Cursor& c, std::string& command);

// Letters, digits and `/_.+-*^:@%#[]<>!|~&?;\`, not starting with `;` or `*`
// (a comment: `cload out gnd 1000f *output loading`). A `$` is in a name
// (`M$1`, `q$a`, `\$93`) but starts a comment at the start of a word and after
// a word that starts with a digit (`1u$ note`).
bool read_name(Cursor& c, Span& name);

// `1m`, `1meg`, `10pF`, `20db`. A number too large for a double (`1e999`) is
// not one here: it is kept as an expression.
bool read_number(Cursor& c, double& value);

bool read_integer(Cursor& c, std::size_t& value);

// The text between the quote `q` at `c` and the matching quote, over `+`
// lines but not past the end of the statement (an unclosed quote is an error
// rather than a grab of the lines up to the next quote of the file)
bool read_quoted(Cursor& c, char q, Span& inside);

// The first quote of the rest of the statement that has text after it and no
// end: `x='1`. A quote with nothing after it is not one.
bool find_open_quote(Cursor c, Cursor& quote);

// The text in `'...'` or `"..."`, or else every character up to a white space
bool read_path(Cursor& c, Span& path);

} // namespace spice
