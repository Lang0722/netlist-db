// The Spectre directive `simulator lang=`, which is found in model files
// that are shared with Spectre.
#pragma once

#include "scan/cursor.h"
#include "spice/diagnostic.h"

namespace spice {

// `simulator lang=spice|spectre`: not HSPICE syntax. `spice` is ignored
// with a warning (the rest of its line too); a section in another language
// is reported and skipped up to the next `simulator lang=spice`, or to the
// end of the text. False when `c` is not at such a line. Else `c` moves
// after it, and `report` is the warning or the error.
bool read_simulator_lang(Cursor& c, Diagnostic& report);

} // namespace spice
