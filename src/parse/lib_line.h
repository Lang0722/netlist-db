// A `.lib` line: the call of a section of a library file, or the definition
// of a section, which is skipped to its `.endl`.
#pragma once

#include <string>
#include <string_view>

#include "scan/cursor.h"

namespace spice {

struct LibLine {
    // true: `.lib 'file' section`. false: `.lib section`, a definition,
    // whose lines only a call reads.
    bool is_call = false;
    std::string_view file; // a call: as written
    std::string section;   // a call: in lower case
};

// The name of a section, where a line defines, calls or ends it: a word not in
// quotes, up to a space, a comma or a `$` comment. So `.lib tt` does not define
// `tt-lv`. Not probed (golden/NOTES.md, "Choices not probed").
bool read_section_name(Cursor& c, Span& name);

// Whether a line, from its text after spaces and tabs, ends a section: `.endl`
// in any letter case. An `.endl` in a comment or a longer word (`.endlx`) does
// not.
bool ends_section(std::string_view text);

// After the `.lib` keyword: whether the line has the form of the definition
// of a section, `.lib <section>`. That is one word not in quotes, and then the
// end of the statement. A line with no word is none: HSPICE rejects it
// (golden/NOTES.md, "Includes and libraries": `ol_lib_bare`). Every reader of
// a file knows a definition by this rule.
bool is_section_definition(const Cursor& c);

// What the searches for an `.endl` line of one file learned: no line after
// the first line break after `none_after` ends a section. Without it, each
// `.lib <section>` line with no `.endl` after it would search to the end of
// the file again: quadratic time in a file of many.
struct EndlSearch {
    std::size_t none_after = static_cast<std::size_t>(-1);
};

// After the `.lib` keyword. For a definition, `c` moves to the end of its
// `.endl` line. False for a line that is neither a call nor a definition with
// an `.endl` after it. `search` is the same for every line of the file.
bool read_lib_line(Cursor& c, LibLine& line, EndlSearch& search);

} // namespace spice
