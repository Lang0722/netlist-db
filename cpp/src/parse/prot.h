// Where the text of a `.prot` region ends: at its `.unprot` line. The
// parse of the statements and the scan of the blocks both pass over such
// text this way.
#pragma once

#include <cstdint>

#include "scan/cursor.h"
#include "spice/diagnostic.h"

namespace spice {

// The end of a protected region whose `.prot` line is at `c` (after the
// `.prot` keyword): the first later line that starts, after spaces, with
// `.unprot` or one of its short forms. `next` is set to the statement
// after that line, and `last_line` to the number of that line. False when
// no line ends the region. The lines before it are not parsed, so their
// text can be anything.
bool find_unprot(const Cursor& c, Cursor& next, std::uint32_t& last_line);

// `.prot freelib` starts a block encrypted for HSPICE, which only HSPICE
// can read: it is skipped up to its `.unprot` line, with a warning. With
// no `.unprot`, the block takes the rest of the file, and this is an error.
// (A plain `.prot` block is not encrypted; it is parsed as usual.)
//
// `c` is after the `.prot` keyword. False when the line is not
// `.prot freelib`. Else `c` moves after the block, and `report` is the
// warning or the error.
bool skip_encrypted_block(Cursor& c, Diagnostic& report);

} // namespace spice
