// The lines that say what to run: `.op`, `.dc`, `.ac` and `.tran` with their sweeps,
// and `.temp`. Rules measured on HSPICE: golden/NOTES.md, "Analysis lines".
#pragma once

#include <string_view>

#include "failure.h"
#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

// Whether `command` (`tran`) is one of the five
bool is_analysis(std::string_view command);

// The text after the name of the analysis `command`, up to the end of the statement:
// `c` moves to the next one
bool read_analysis(Cursor& c, std::string_view command, Analysis& analysis, Failure& failure);

} // namespace spice
