// The encrypted blocks: `.prot freelib` and the encrypted lines below it.
#pragma once

#include "scan/cursor.h"
#include "spice/diagnostic.h"

namespace spice {

// `.prot freelib` (or another encryption) starts a block only HSPICE can read:
// skipped, with a warning. The decoding of the text has made its lines blank
// (text/encrypted.h), so it ends before the next line that is not blank, its
// `.unprot` line as a rule. A plain `.prot` region is parsed as usual. `c` is
// after the `.prot` keyword; false when the line names no encryption.
bool skip_encrypted_block(Cursor& c, Diagnostic& report);

} // namespace spice
