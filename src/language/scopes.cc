// The instance paths of a place.
#include "language/scopes.h"

#include "hier/roots.h"

namespace spice::language {

Scopes scopes_at(const Place& place, bool wait) {
    Scopes answer;
    Reader& reader = place.deck->reader();
    std::uint32_t level = reader.level_at(place.file, place.offset);
    if (level == editor::kNone) return answer;
    if (waits_for_facts(place, level, wait)) {
        answer.waits = Waits{true, place.deck, ""};
        return answer;
    }
    const Contexts& contexts = reader.contexts(level);
    answer.found = true;
    answer.level = reader.cell_of(level);
    answer.how = contexts.how;
    answer.more = contexts.more;
    if (contexts.how == How::Written) {
        const SubcktDef* def = reader.document().sources[answer.level].subckt;
        answer.subckt = qualified_name(*def);
        return answer;
    }
    for (const std::unique_ptr<Context>& context : contexts.list) {
        answer.paths.push_back(context->instance);
    }
    return answer;
}

} // namespace spice::language
