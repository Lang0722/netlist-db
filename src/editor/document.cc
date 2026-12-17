#include "editor/document.h"

#include <set>
#include <utility>

#include "editor/faults.h"
#include "editor/names.h"
#include "editor/outline.h"
#include "editor/places.h"

namespace spice::editor {

namespace {

// The files that an include line asks for and that cannot be read, as
// files with no text: an editor watches them, to read the deck again when
// one appears.
void add_missing_files(const Deck& deck, Document& document) {
    std::set<std::pair<std::string, std::string>> added;
    for (const IncludeResult& include : deck.includes) {
        if (include.ok() || !added.insert({include.path, include.section}).second) continue;
        File missing;
        missing.path = include.path;
        missing.section = include.section;
        document.files.push_back(std::move(missing));
    }
}

} // namespace

Document read_document(const Deck& deck, const std::vector<const Netlist*>& netlists,
                       const std::unordered_map<const SourceFile*, LineMap>& lines) {
    Document document;
    document.files.resize(deck.files.size());
    for (std::size_t f = 0; f < deck.files.size(); ++f) {
        const SourceFile& parsed = *deck.files[f];
        File& file = document.files[f];
        file.path = parsed.path;
        file.section = parsed.section;
        file.text = parsed.text;
        file.joins = parsed.joins;
        file.line_starts = line_starts(file.text);
        auto map = lines.find(&parsed);
        if (map != lines.end() && !map->second.is_identity()) file.lines = &map->second;
    }
    read_names(deck, netlists, document);
    read_outline(deck, document);
    read_faults(deck, document);
    add_missing_files(deck, document);
    return document;
}

} // namespace spice::editor
