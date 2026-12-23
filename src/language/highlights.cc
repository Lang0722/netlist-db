// The places of a document that name what a place names.
#include "language/highlights.h"

#include <algorithm>
#include <set>
#include <utility>

#include "language/lookup.h"
#include "language/references.h"

namespace spice::language {

Highlights highlights(const Place& place, bool wait) {
    Highlights answer;
    if (waits_for_deck(place, wait)) {
        answer.waits = Waits{true, place.deck, ""};
        return answer;
    }
    Reader& reader = place.deck->reader();
    std::vector<std::uint32_t> files = files_of_document(place);
    auto in_document = [&](std::uint32_t file) {
        return std::find(files.begin(), files.end(), file) != files.end();
    };
    // (a section that several sections call is read once for each)
    std::set<std::pair<std::uint32_t, std::size_t>> marked;
    auto mark = [&](std::uint32_t file, Span span, bool defined) {
        if (!marked.emplace(file, span.start).second) return;
        answer.marks.push_back(Highlight{file, span, defined});
    };
    NetAt net;
    if (net_named(reader, place.file, place.offset, net)) {
        if (net.is_port && in_document(net.port.file)) mark(net.port.file, net.port.name, true);
        for (const FilePlace& found : net_places(reader, net.net, &files)) {
            mark(found.file, found.span, false);
        }
        return answer;
    }
    Asked asked;
    if (!asked_at(reader, place.file, place.offset, asked)) return answer;
    for (const Target& target : definitions(reader, asked)) {
        if (target.kind == Target::Kind::File) continue;
        if (in_document(target.file)) mark(target.file, target.name, true);
        for (const FilePlace& found : uses_of(reader, target, &files)) {
            mark(found.file, found.span, false);
        }
    }
    return answer;
}

} // namespace spice::language
