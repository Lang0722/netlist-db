// Where the name at a place is defined.
#include "language/definition.h"

#include "language/lookup.h"

namespace spice::language {

Definition definition(const std::vector<Place>& places, bool wait) {
    Definition answer;
    for (const Place& place : places) {
        Reader& reader = place.deck->reader();
        Asked asked;
        if (!asked_at(reader, place.file, place.offset, asked)) continue;
        if (waits_for_facts(place, asked.level, wait)) {
            answer.waits = Waits{true, place.deck, ""};
            return answer;
        }
        std::vector<Target> found = definitions(reader, asked);
        if (!answer.asks || !found.empty()) {
            answer.asks = true;
            answer.asked = asked;
            answer.deck = place.deck;
            answer.found = std::move(found);
        }
        if (!answer.found.empty()) break;
    }
    return answer;
}

} // namespace spice::language
