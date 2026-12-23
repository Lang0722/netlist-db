// The encrypted blocks: `.prot freelib` up to its `.unprot` line.
#pragma once

#include "scan/cursor.h"
#include "spice/diagnostic.h"

namespace spice {

// `.prot freelib` starts a block only HSPICE can read: skipped up to its
// `.unprot` with a warning, or, with no `.unprot`, to the end of the file
// with an error. A plain `.prot` region is parsed as usual. `c` is after the
// `.prot` keyword; false when the line is not `.prot freelib`.
bool skip_encrypted_block(Cursor& c, Diagnostic& report);

} // namespace spice
