// The diagnostics of a document: what the parser could not read in each
// of its files, each with the text that it is about (an editor marks
// that text).
#pragma once

#include "editor/document.h"
#include "spice/tree.h"

namespace spice::editor {

// The most diagnostics of one file that a document keeps; the count of
// the rest is one more, at the start of the file.
constexpr std::size_t kMaxFaultsOfFile = 5000;

// Fills the faults of `document` from `deck`, in the order of the files:
// the errors of the statements of each one (also in its subckts), and its
// include lines whose file could not be read, in the order of the text.
void read_faults(const Deck& deck, Document& document);

} // namespace spice::editor
