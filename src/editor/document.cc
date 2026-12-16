#include "editor/document.h"

#include <set>
#include <utility>

#include "editor/faults.h"
#include "editor/names.h"
#include "editor/outline.h"

namespace spice::editor {

namespace {

// Adds the files that an include line asks for and that cannot be read:
// each is a file with no text, which no level reads. An editor watches
// them too, and reads the deck again when one of them appears.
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

Document load(const Options& options) {
    ParseOptions parse;
    parse.title_line = TitleLine::Auto;
    parse.supply = options.supply;
    std::vector<TopFile> tops = {{options.path, ""}};
    for (const std::string& section : options.sections) tops.push_back({options.path, section});
    Deck deck = parse_deck(tops, parse);

    Document document;
    document.files.resize(deck.files.size());
    read_names(deck, document);
    read_outline(deck, document);
    read_faults(deck, document);
    // (the tables are made: the texts leave the tree, which ends here)
    for (std::size_t f = 0; f < deck.files.size(); ++f) {
        document.files[f].path = std::move(deck.files[f]->path);
        document.files[f].section = std::move(deck.files[f]->section);
        document.files[f].text = std::move(deck.files[f]->text);
    }
    add_missing_files(deck, document);
    return document;
}

} // namespace spice::editor
