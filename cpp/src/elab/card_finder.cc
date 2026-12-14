#include "elab/card_finder.h"

#include "text/chars.h"

namespace spice {

const CardFinder::Cards& CardFinder::cards_of(const Level& level) {
    auto known = by_level_.find(&level);
    if (known != by_level_.end()) return known->second;
    Cards& cards = by_level_[&level];
    for (const Item<Model>& model : level.models) {
        cards[ascii_lower(model.text(model->name))] = &model;
    }
    return cards;
}

const Item<Model>* CardFinder::find(const InstancePath& path, std::string_view name,
                                    std::size_t& level) {
    std::string key = ascii_lower(name);
    auto in_level = [&](const Level& here) -> const Item<Model>* {
        const Cards& cards = cards_of(here);
        auto found = cards.find(key);
        return found == cards.end() ? nullptr : found->second;
    };
    for (std::size_t k = path.size(); k-- > 0;) {
        level = k;
        // (a card of an active `.if` branch is nearer than one of its level)
        const std::vector<const Level*>& branches = *path[k].branches;
        for (std::size_t b = branches.size(); b-- > 0;) {
            if (const Item<Model>* card = in_level(*branches[b])) return card;
        }
        if (const Item<Model>* card = in_level(*path[k].level)) return card;
    }
    return nullptr;
}

} // namespace spice
