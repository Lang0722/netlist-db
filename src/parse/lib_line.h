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

// After the keyword and its spaces. For a definition, `c` moves to the end of
// its `.endl` line.
bool read_lib_line(Cursor& c, LibLine& line);

} // namespace spice
