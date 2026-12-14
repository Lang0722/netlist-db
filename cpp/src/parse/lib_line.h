// A `.lib` line: the call of a section of a library file, or the
// definition of a section, which is skipped to its `.endl`.
#pragma once

#include <string>
#include <string_view>

#include "scan/cursor.h"

namespace spice {

struct LibLine {
    // true: `.lib 'file' section`, the call of a section.
    // false: `.lib section`, a definition. Its lines are not read here: a
    // call reads them.
    bool is_call = false;
    std::string_view file; // a call: the file name, as written
    std::string section;   // a call: the name of the section, in lower case
};

// The rest of a `.lib` line after its keyword and the spaces after it. For
// a definition, `c` moves to the end of its `.endl` line.
bool read_lib_line(Cursor& c, LibLine& line);

} // namespace spice
