// What the answers share: when they wait for the facts, the files of a
// document, and a place of it in a deck.
#include "language/answers.h"

namespace spice::language {

std::optional<Waits> waits_for_facts(const Place& place, std::uint32_t level, bool wait) {
    Reader& reader = place.deck->reader();
    if (!wait || level == editor::kNone || reader.facts() != nullptr) return std::nullopt;
    if (!reader.needs_facts(level)) return std::nullopt;
    return Waits{place.deck, ""};
}

std::optional<Waits> waits_for_deck(const Place& place, bool wait) {
    const auto levels = static_cast<std::uint32_t>(place.deck->document().levels.size());
    for (std::uint32_t level = 0; level < levels; ++level) {
        if (std::optional<Waits> waits = waits_for_facts(place, level, wait)) return waits;
    }
    return std::nullopt;
}

std::vector<std::uint32_t> files_of_document(const Place& place) {
    const editor::Document& document = place.deck->document();
    const std::string& path = document.files[place.file].path;
    std::vector<std::uint32_t> files;
    for (std::uint32_t f = 0; f < document.files.size(); ++f) {
        if (document.files[f].path == path) files.push_back(f);
    }
    return files;
}

bool locate(const Place& document, editor::TextPlace at, Place& found) {
    const editor::Document& tables = document.deck->document();
    const editor::File* chosen = nullptr;
    std::uint32_t file = 0;
    for (std::uint32_t f : files_of_document(document)) {
        const editor::File& of = tables.files[f];
        if (at.line < of.base_line || at.line >= editor::end_line(of)) continue;
        if (chosen == nullptr || (chosen->section.empty() && !of.section.empty())) {
            chosen = &of;
            file = f;
        }
    }
    if (chosen == nullptr) return false;
    std::optional<std::size_t> offset = editor::offset_of(*chosen, at);
    if (!offset) return false;
    found = Place{document.deck, file, *offset};
    return true;
}

std::vector<Place> places_at(const std::vector<Place>& documents, editor::TextPlace at) {
    std::vector<Place> found;
    for (const Place& document : documents) {
        Place place;
        if (locate(document, at, place)) found.push_back(place);
        if (found.empty()) break; // (not in its own deck)
    }
    return found;
}

} // namespace spice::language
