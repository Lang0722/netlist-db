// What the answers share: when they wait for the facts, and the files of a
// document.
#include "language/answers.h"

namespace spice::language {

bool waits_for_facts(const Place& place, std::uint32_t level, bool wait) {
    Reader& reader = place.deck->reader();
    return wait && level != SPICE_NONE && reader.facts() == nullptr && reader.needs_facts(level);
}

bool waits_for_deck(const Place& place, bool wait) {
    Reader& reader = place.deck->reader();
    if (!wait || reader.facts() != nullptr || place.deck->session() == nullptr) return false;
    for (const editor::LevelSource& source : reader.document().sources) {
        if (source.subckt != nullptr && source.netlist == 0 && source.alter == 0) return true;
    }
    return false;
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

} // namespace spice::language
