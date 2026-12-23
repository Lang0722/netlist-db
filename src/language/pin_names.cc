// The port names of the nodes of the X lines of some lines of a document.
#include "language/pin_names.h"

#include <algorithm>

#include "language/lookup.h"
#include "text/chars.h"

namespace spice::language {

PinNames pin_names(const Place& place, editor::TextPlace from, editor::TextPlace to, bool wait) {
    PinNames answer;
    if (waits_for_deck(place, wait)) {
        answer.waits = Waits{true, place.deck, ""};
        return answer;
    }
    Reader& reader = place.deck->reader();
    for (std::uint32_t file : files_of_document(place)) {
        const editor::File& f = reader.document().files[file];
        std::size_t start = 0;
        std::size_t stop = 0;
        if (!editor::byte_range(f, from, to, start, stop)) continue;
        auto first = std::lower_bound(
            f.sites.begin(), f.sites.end(), start,
            [](const editor::Site& site, std::size_t at) { return site.start < at; });
        for (auto site = first; site != f.sites.end() && site->start < stop; ++site) {
            if (site->kind() != editor::SiteKind::Pin) continue;
            // (a section that several sections call is read once for each)
            if (!answer.names.empty() && answer.names.back().file == file &&
                answer.names.back().offset == site->start) {
                continue;
            }
            if (answer.names.size() >= kMaxHints) return answer;
            Asked asked;
            if (!asked_at(reader, file, site->start, asked)) continue;
            std::vector<Target> ports = definitions(reader, asked);
            if (ports.empty()) continue;
            std::string_view port = reader.text(ports.front().file, ports.front().name);
            if (equals_ignore_case(port, reader.text(file, asked.word))) continue;
            answer.names.push_back(PinName{file, site->start, std::string(port) + ":"});
        }
    }
    return answer;
}

} // namespace spice::language
