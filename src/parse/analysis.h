// The analyses: `.op`, `.dc`, `.ac` and `.tran`, with their sweeps. The forms are
// those of the HSPICE reference manual, Commands and Control Options.
#pragma once

#include <string_view>

#include "failure.h"
#include "scan/cursor.h"
#include "spice/tree.h"

namespace spice {

// Whether `command` (`tran`) is one of the four
bool is_analysis(std::string_view command);

// The text after the name of the analysis `command`, up to the end of the statement:
// `c` moves to the next one. Fails with a warning where the line does not read.
bool read_analysis(Cursor& c, std::string_view command, Analysis& analysis, Failure& failure);

} // namespace spice
