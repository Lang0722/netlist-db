// The document of the C API (spice/editor.h): the deck of a document in an
// editor, and its tables as the header gives them.
#pragma once

#include <memory>
#include <vector>

#include "language/deck.h"
#include "spice/editor.h"

struct spice_document {
    std::unique_ptr<spice::language::LanguageDeck> deck;
    // The files and faults of the tables as the header gives them
    std::vector<spice_document_file> files;
    std::vector<spice_symbol> symbols;
    std::vector<spice_fault> faults;
    spice_document_view view;
};
