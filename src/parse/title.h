// The title line: how line 1 of a top file is read, in each TitleLine mode.
#pragma once

#include "scan/cursor.h"
#include "spice/parser.h"
#include "spice/tree.h"

namespace spice {

// Reads line 1 at `c` as `mode` says and moves `c` after the title line, if
// any. Fills `file.title` (NotDot) or `file.title_info` (Auto, Yes), and may
// add TitleIsElement (NotDot) or PlusAfterTitle (Auto, Yes: a `+` line right
// after the title, which is skipped) to `file.root`.
void read_title(Cursor& c, TitleLine mode, SourceFile& file);

} // namespace spice
