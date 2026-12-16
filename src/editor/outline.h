// The outline of a document: its subckts with what they hold, its models,
// parameters and elements (the symbols of spice/editor.h).
#pragma once

#include "editor/document.h"
#include "spice/tree.h"

namespace spice::editor {

// The most entries of an outline that are not subckts (a deck of a
// million devices would give an outline that no editor shows). Every
// subckt is listed; where the entries end, each level counts the rest in
// one last entry.
constexpr std::size_t kMaxOutlineElements = 20000;

// Fills the outline of `document` from the top files of `deck`: the
// document and each of its `.lib` sections, in the order of the files of
// `deck`. The definitions of `document` are read already (names.h).
void read_outline(const Deck& deck, Document& document);

} // namespace spice::editor
