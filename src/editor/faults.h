// The diagnostics of a document, each with the text that it is about.
#pragma once

#include "editor/document.h"
#include "spice/tree.h"

namespace spice::editor {

// Per file; one more diagnostic, at the start of the file, counts the rest.
constexpr std::size_t kMaxFaultsOfFile = 5000;

// In file order: the errors of the statements of each file (also in its
// subckts) and its include lines whose file could not be read, in text order.
void read_faults(const Deck& deck, Document& document);

} // namespace spice::editor
