// Whether two reads of a deck found the same, or would find it.
#pragma once

#include <vector>

#include "deck/file_stamp.h"
#include "spice/parser.h"
#include "spice/tree.h"

namespace spice {

// No: all that can be computed of `was` is true for `now`, too. Both have the
// same files, one for one (the loader took them over, ParseOptions::before), and
// each include line leads to the same one. Maybe: only the notes of a file that
// ParseOptions::reader has read can be others
Changed changed(const Deck& was, const Deck& now);

// The same for ParseOptions::before and what `parse_top_files` would give now. A
// text that is different is not parsed for that, however long it is
Changed changed(const std::vector<TopFile>& tops, const ParseOptions& options);

} // namespace spice
