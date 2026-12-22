#include "hier/lists.h"

namespace spice {

ListNumber Lists::below(ListNumber above, const Level& level) {
    if (level.models.empty() && (!subckts_ || level.subckts.empty())) return above;
    const ListNumber next = numbers_.size() + 1;
    return numbers_.emplace(std::make_pair(above, &level), next).first->second;
}

ListNumber Lists::with_branches(ListNumber above, const Level& level,
                                const std::vector<const Level*>& branches) {
    ListNumber list = below(above, level);
    for (const Level* branch : branches) list = below(list, *branch);
    return list;
}

} // namespace spice
