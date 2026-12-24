// The deck of a document, read with the texts of the editor.
#include "lsp/deck.h"

#include <optional>
#include <string_view>
#include <utility>

#include "deck/paths.h"
#include "lsp/uri.h"
#include "spice/text.h"

namespace spice::lsp {

namespace {

// The written line `line` of file `file`; none for a line its text does not
// cover
std::optional<std::string_view> line_of(const Deck& deck, std::uint32_t file,
                                        std::uint32_t line) {
    return editor::written_line(deck.language->document().files[file], line);
}

} // namespace

Position Deck::position(std::uint32_t file, std::size_t offset) const {
    editor::TextPlace place = editor::place_of(language->document().files[file], offset);
    std::string_view line = line_of(*this, file, place.line).value_or(std::string_view());
    return {place.line, utf16_column(line, place.column)};
}

editor::TextPlace Deck::text_place(const std::string& path, Position position) const {
    for (std::uint32_t file : files_of(path)) {
        if (std::optional<std::string_view> line = line_of(*this, file, position.line)) {
            return {position.line, byte_column(*line, position.character)};
        }
    }
    return {position.line, position.character};
}

std::vector<std::uint32_t> Deck::files_of(const std::string& path) const {
    std::vector<std::uint32_t> found;
    for (std::uint32_t f = 0; f < files.size(); ++f) {
        if (files[f].path == path) found.push_back(f);
    }
    return found;
}

const std::string* Deck::root_uri() const {
    for (const DeckFile& file : files) {
        if (file.path == root) return &file.uri;
    }
    return nullptr;
}

Deck load_deck(const std::string& root, std::shared_ptr<const Buffers> buffers, const Uris& uris,
               std::uint64_t revision) {
    language::DeckOptions options;
    options.path = root;
    auto named = uris.find(root);
    if (named != uris.end()) path_of_uri(named->second, options.path);
    options.supply = [buffers](const std::string& path, SuppliedText& supplied) {
        auto open = buffers->find(real_path(path));
        if (open == buffers->end()) return false;
        supplied.text = decode_text(*open->second);
        return true;
    };
    Deck deck;
    deck.root = root;
    deck.revision = revision;
    deck.language = language::LanguageDeck::load(options);
    for (const editor::File& read : deck.language->document().files) {
        DeckFile file;
        file.path = real_path(read.path);
        auto open = uris.find(file.path);
        file.uri = open != uris.end() ? open->second : uri_of(normal(read.path));
        deck.files.push_back(std::move(file));
    }
    return deck;
}

} // namespace spice::lsp
