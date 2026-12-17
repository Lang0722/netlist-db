// The outline of a document: its subckts with what they hold (their ports as
// their detail), its models, parameters and elements, and its `.lib`
// sections, each holding its entries (the symbols of editor/tables.h).
#pragma once

#include "editor/document.h"
#include "spice/tree.h"

namespace spice::editor {

// The most entries that are not subckts: no editor shows a million. Every
// subckt is listed; past the limit, each level counts the rest in one entry.
constexpr std::size_t kMaxOutlineElements = 20000;

// From the top files of `deck` (the document and its `.lib` sections), once
// `read_names` has run.
void read_outline(const Deck& deck, Document& document);

} // namespace spice::editor
