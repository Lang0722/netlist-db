// Where the text of a `.prot` region ends: at its `.unprot` line.
#pragma once

#include <cstdint>

#include "scan/cursor.h"
#include "spice/diagnostic.h"

namespace spice {

// From after the `.prot` keyword: the first later line that starts, after
// spaces, with `.unprot` or a short form; `next` is the statement after it
// and `last_line` its number. False when no line ends the region. The lines
// before it are not parsed, so their text can be anything.
bool find_unprot(const Cursor& c, Cursor& next, std::uint32_t& last_line);

// `.prot freelib` starts a block only HSPICE can read: skipped up to its
// `.unprot` with a warning, or, with no `.unprot`, to the end of the file
// with an error. A plain `.prot` block is parsed as usual. `c` is after the
// `.prot` keyword; false when the line is not `.prot freelib`.
bool skip_encrypted_block(Cursor& c, Diagnostic& report);

} // namespace spice
