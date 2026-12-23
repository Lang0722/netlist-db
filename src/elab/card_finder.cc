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

// The types of the `.model` cards that HSPICE reads itself
bool is_built_in_type(std::string_view type) {
    return is_one_of(type, {"amp", "c",    "core", "csw", "d",   "l",    "lpnp", "nmf",
                            "njf", "nmos", "npn",  "opt", "pjf", "plot", "pmf",  "pmos",
                            "pnp", "r",    "s",    "sp",  "sw",  "u",    "w"});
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

std::string missing_card_message(RecordKind kind, const MissingCard& missing) {
    const std::string name(missing.model);
    const char* types = "";
    bool or_parameter = false; // the word can be a parameter too (elab/rcl_line.h)
    switch (kind) {
    case RecordKind::Mosfet: {
        SelectError error;
        error.kind = SelectError::Kind::NoModel;
        error.name = name;
        return error.message();
    }
    case RecordKind::Bjt: types = "NPN or PNP"; break;
    case RecordKind::Diode: types = "D"; break;
    case RecordKind::Resistor: types = "R", or_parameter = true; break;
    case RecordKind::Capacitor: types = "C", or_parameter = true; break;
    default: types = "L", or_parameter = true; break;
    }
    if (missing.card != nullptr) {
        return "the model `" + name + "` is of the type `" +
               std::string(missing.card->text((*missing.card)->type_text)) +
               "`, and the line needs one of the type " + types;
    }
    return std::string("no ") + types + " card `" + name + "`" +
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
    } else if (netlist.has_protected) {
        out.kind = Callee::Kind::Protected;
    }
    return out;
}

} // namespace spice
