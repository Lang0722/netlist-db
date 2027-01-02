// The parse of one file: its text into its statements, level by level.
#pragma once

#include <functional>

#include "spice/tree.h"

namespace spice {

// Gets each include line of a file as soon as it is read, in the order of the
// text: the loader reads the files that they name on other threads while the
// parse goes on.
using OnInclude = std::function<void(const Include& line)>;

// Reads the text of `file` (DecodedText), as `file` says how it is read, into
// the rest of it. This alone makes it: two files whose texts are the same and
// are read in the same way are the same. A statement that does not read whole
// becomes one diagnostic at its start, and the parse goes on at the next
// statement.
void parse_file(SourceFile& file, const OnInclude& on_include);

} // namespace spice
