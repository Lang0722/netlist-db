// A deck as the server holds it: the engine's deck of a document (the parse,
// its tables and its answers) and the files it includes, each with its URI,
// and the places in them with the columns of the editor.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "editor/places.h"
#include "language/deck.h"
#include "lsp/columns.h"

namespace spice::lsp {

// The texts of the documents that are open in the editor, by canonical path:
// the parser reads these and not the files. A snapshot: a change in the
// editor makes a new one.
using Buffers = std::unordered_map<std::string, std::shared_ptr<const std::string>>;

// The URIs of the documents that are open in the editor, as it names them,
// by canonical path
using Uris = std::unordered_map<std::string, std::string>;

// One text of a deck: a whole file, or a `.lib` section of one
struct DeckFile {
    std::string path; // canonical, by which files are compared
    // The URI of the file for the editor: that of its open document, else the
    // path as the deck reads it (under the folder of the document, links not
    // followed)
    std::string uri;
};

struct Deck {
    std::string root;            // the document, a canonical path
    std::vector<DeckFile> files; // in the order of the deck, as the engine numbers them
    std::shared_ptr<const language::LanguageDeck> language;
    // The count of the changes of the texts when the parse read them (see the
    // session): a deck is that of the texts up to this change
    std::uint64_t revision = 0;

    // The editor position of byte `offset` of file `file`
    Position position(std::uint32_t file, std::size_t offset) const;
    // The place as written of the editor position `position` of the document
    // `path`
    editor::TextPlace text_place(const std::string& path, Position position) const;
    // The files that are the whole file or a section of the document `path`
    std::vector<std::uint32_t> files_of(const std::string& path) const;
    // The URI of the file of the document of the deck; null when it has none
    const std::string* root_uri() const;
    // The text that the parse holds of its document, when it is `text`; else
    // null
    std::shared_ptr<const std::string> own_text(const std::string& text) const;
};

// Frees `deck` on a thread (the parse of a long one takes a while to free), and
// gives its memory back to the system.
void free_deck(Deck deck);

// Parses the document `root` (a canonical path) and the files it includes,
// with the `.lib` sections it defines; the texts of `buffers` stand for their
// files. `uris` names the open documents: the deck is read under the name
// that the editor has for `root`, so the files it includes are named under
// the same folder. `before`: an earlier parse of it, or null
// (LoadOptions::before).
Deck load_deck(const std::string& root, const std::shared_ptr<const Buffers>& buffers,
               const Uris& uris, std::uint64_t revision,
               std::shared_ptr<const query::Parsed> before);

} // namespace spice::lsp
