#include "elab/card_finder.h"

#include "text/chars.h"

namespace spice {

namespace {

bool line_uses(RecordKind kind, ModelType type) {
    switch (kind) {
    case RecordKind::Resistor: return type == ModelType::R;
    case RecordKind::Capacitor: return type == ModelType::C;
    case RecordKind::Inductor: return type == ModelType::L;
    case RecordKind::Diode: return type == ModelType::D;
    case RecordKind::Bjt: return type == ModelType::Npn || type == ModelType::Pnp;
    default: return false;
    }
}

} // namespace

bool inductor_level_wrong(const Item<Model>& card) {
    const KeyValue* level = nullptr;
    for (const KeyValue& kv : card->params) {
        if (equals_ignore_case(card.text(kv.key), "level")) level = &kv;
    }
    if (level == nullptr) return true;
    return level->value.is_number() && level->value.as_number() != 3;
}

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
        // A card of an active `.if` branch is nearer than one of its level.
        const std::vector<const Level*>& branches = *path[k].branches;
        for (std::size_t b = branches.size(); b-- > 0;) {
            if (const Item<Model>* card = in_level(*branches[b])) return card;
        }
        if (const Item<Model>* card = in_level(*path[k].level)) return card;
    }
    return nullptr;
}

LineCard CardFinder::line_card(const InstancePath& path, RecordKind kind, std::string_view name) {
    LineCard out;
    out.card = find(path, name, out.level);
    if (out.card == nullptr) {
        out.status = LineCard::Status::NoCard;
    } else {
        bool usable = line_uses(kind, (*out.card)->type);
        out.status = usable ? LineCard::Status::Found : LineCard::Status::WrongType;
    }
    return out;
}

} // namespace spice
