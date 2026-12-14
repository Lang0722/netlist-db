// The title line: how line 1 of a top file is read, in each TitleLine mode.
#pragma once

#include "scan/cursor.h"
#include "spice/parser.h"
#include "spice/tree.h"

namespace spice {

// Reads line 1 of the text at `c` (the start of `file`) as `mode` says,
// and moves `c` after the title line, when there is one. It fills
// `file.title` (NotDot) or `file.title_info` (Auto, Yes), and adds to the
// diagnostics of `file.root`: TitleIsElement (NotDot), or PlusAfterTitle
// (Auto, Yes: a `+` line right after the title line, which is skipped).
void read_title(Cursor& c, TitleLine mode, SourceFile& file);

} // namespace spice
