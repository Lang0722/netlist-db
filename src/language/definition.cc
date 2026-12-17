// Where the name at a place is defined.
#include "language/definition.h"

#include "language/lookup.h"

namespace spice::language {

Definition definition(const std::vector<Place>& places, bool wait) {
    Definition answer;
    for (std::size_t k = 0; k < places.size(); ++k) {
        Reader& reader = places[k].deck->reader();
        Asked asked;
        if (!asked_at(reader, places[k].file, places[k].offset, asked)) continue;
        if (waits_for_facts(places[k], asked.level, wait)) {
            answer.waits = Waits{true, k, ""};
            return answer;
        }
        std::vector<Target> found = definitions(reader, asked);
        if (!answer.asks || !found.empty()) {
            answer.asks = true;
            answer.asked = asked;
            answer.deck = k;
            answer.found = std::move(found);
        }
        if (!answer.found.empty()) break;
    }
    return answer;
}

} // namespace spice::language
