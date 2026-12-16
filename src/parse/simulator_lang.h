// The Spectre directive `simulator lang=`, found in model files shared with
// Spectre.
#pragma once

#include "scan/cursor.h"
#include "spice/diagnostic.h"

namespace spice {

// `lang=spice` is ignored with a warning (with the rest of its line); a
// section in another language is reported and skipped up to the next
// `simulator lang=spice` or the end of the text. False when `c` is not at
// such a line.
bool read_simulator_lang(Cursor& c, Diagnostic& report);

} // namespace spice
