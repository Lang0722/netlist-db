#include "elab/card_finder.h"

#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// The types of the cards that a line can use, two for a Q or J line
struct CardTypes {
    const char* text; // in a message
    ModelType first;
    ModelType second;
};
constexpr CardTypes only(const char* text, ModelType type) { return {text, type, type}; }

CardTypes card_types(const ElementLine& line) {
    switch (line.kind()) {
    case RecordKind::Resistor: return only("R", ModelType::R);
    case RecordKind::Capacitor: return only("C", ModelType::C);
    case RecordKind::Inductor: return only("L", ModelType::L);
    case RecordKind::MutualInductor: return only("CORE", ModelType::Core);
    case RecordKind::Diode: return only("D", ModelType::D);
    case RecordKind::Bjt: return {"NPN or PNP", ModelType::Npn, ModelType::Pnp};
    case RecordKind::Jfet: return {"NJF or PJF", ModelType::Njf, ModelType::Pjf};
    default: break;
    }
    // A T or U line has no model key. (Decks `sline_type_wrong`, `tline_type_wrong`,
    // `uline_type_wrong`, `wline_type_wrong*`)
    const string_view key = line.text(line.multiport().model_key);
    if (key.empty() || equals_ignore_case(key, "umodel")) return only("U", ModelType::U);
    if (is_one_of(key, {"mname", "smodel"})) return only("S", ModelType::S);
    return only("W", ModelType::W);
}

// The types of the `.model` cards that HSPICE reads itself
bool is_built_in_type(std::string_view type) {
    return is_one_of(type, {"amp", "c",    "core", "csw", "d",   "l",    "lpnp", "nmf",
                            "njf", "nmos", "npn",  "opt", "pjf", "plot", "pmf",  "pmos",
                            "pnp", "r",    "s",    "sp",  "sw",  "u",    "w"});
}

} // namespace

const Value* card_level(const Item<Model>& card) {
    const Value* level = nullptr;
    for (const KeyValue& kv : card->params) {
        if (equals_ignore_case(card.text(kv.key), "level")) level = &kv.value;
    }
    return level;
}

bool inductor_level_wrong(const Item<Model>& card) {
    const Value* level = card_level(card);
    return level == nullptr || (level->is_number() && level->as_number() != 3);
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

LineCard CardFinder::line_card(const InstancePath& path, const ElementLine& line,
                               std::string_view name) {
    LineCard out;
    out.card = find(path, name, out.level);
    if (out.card == nullptr) {
        out.status = LineCard::Status::NoCard;
    } else {
        const CardTypes types = card_types(line);
        const ModelType type = (*out.card)->type;
        const bool usable = type == types.first || type == types.second;
        out.status = usable ? LineCard::Status::Found : LineCard::Status::WrongType;
    }
    return out;
}

std::string missing_card_message(const ElementLine& line, std::string_view name,
                                 const LineCard& found) {
    const std::string model = ticked(name);
    const char* types = card_types(line).text;
    if (found.card != nullptr) {
        return "the model " + model + " is of the type `" +
               std::string(found.card->text((*found.card)->type_text)) +
               "`, and the line needs one of the type " + types;
    }
    // the word of an R, C or L line can be a parameter too (elab/rcl_line.h)
    const bool or_parameter = line.kind() == RecordKind::Resistor ||
                              line.kind() == RecordKind::Capacitor ||
                              line.kind() == RecordKind::Inductor;
    return std::string("no ") + types + " card " + model +
           (or_parameter ? ", nor a parameter of this name," : "") +
           " on the instance path of the line";
}

Callee CardFinder::callee(const Netlist& netlist, const InstancePath& path,
                          const ElementLine& line) {
    Callee out;
    out.card = find(path, line.text(line.subckt_call().subckt), out.level);
    if (out.card != nullptr) {
        const std::string type = ascii_lower(out.card->text((*out.card)->type_text));
        out.kind = is_built_in_type(type) ? Callee::Kind::None : Callee::Kind::ModelType;
    } else if (netlist.has_hdl) {
        out.kind = Callee::Kind::Hdl;
    }
    return out;
}

} // namespace spice
