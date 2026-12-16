#include "query/model.h"

#include <algorithm>
#include <cmath>

namespace spice::query {

Diag diag(Level level, const char* code, std::string message) {
    Diag d;
    d.level = level;
    d.code = code;
    d.message = std::move(message);
    return d;
}

Diag diag(Level level, const char* code, std::string message, LocIdx loc) {
    Diag d = diag(level, code, std::move(message));
    d.has_loc = true;
    d.loc = loc;
    return d;
}

bool Def::rcl_end(std::size_t elem, std::uint32_t& end) const {
    auto at = std::lower_bound(rcl_ends.begin(), rcl_ends.end(), elem,
                               [](const auto& entry, std::size_t i) { return entry.first < i; });
    if (at == rcl_ends.end() || at->first != elem) return false;
    end = at->second;
    return true;
}

const char* level_name(Level level) {
    switch (level) {
    case Level::Error: return "error";
    case Level::Warning: return "warning";
    case Level::Info: return "info";
    }
    return "";
}

CardParam compact(const ParamDef& param) {
    CardParam card;
    card.name = param.name;
    card.line = param.loc.line;
    if (param.has_text) {
        card.start = param.text.start;
        card.end = param.text.end;
    }
    card.num = param.has_num ? param.num : std::nan("");
    return card;
}

ParamDef card_param(const CardParam& param, const ModelDef& card) {
    ParamDef full;
    full.name = param.name;
    full.has_text = param.start < param.end;
    full.text = TextRef{card.loc.file, param.start, param.end};
    full.has_num = !std::isnan(param.num);
    full.num = param.num;
    full.loc = LocIdx{card.loc.file, param.line};
    full.alter = card.alter;
    return full;
}

std::string_view kind_name(ElemKind kind, char letter) {
    static constexpr std::string_view kLetters = "abcdefghijklmnopqrstuvwxyz";
    switch (kind) {
    case ElemKind::Resistor: return "resistor";
    case ElemKind::Capacitor: return "capacitor";
    case ElemKind::Inductor: return "inductor";
    case ElemKind::Vsource: return "vsource";
    case ElemKind::Isource: return "isource";
    case ElemKind::Mosfet: return "mosfet";
    case ElemKind::Bjt: return "bjt";
    case ElemKind::Diode: return "diode";
    case ElemKind::Instance: return "instance";
    case ElemKind::Other: break;
    }
    if (letter < 'a' || letter > 'z') return "other";
    return kLetters.substr(static_cast<std::size_t>(letter - 'a'), 1);
}

PinRole pin_role(ElemKind kind, std::size_t index) {
    static constexpr const char* kMosfet[] = {"d", "g", "s", "b"};
    static constexpr const char* kBjt[] = {"c", "b", "e", "s"};
    static constexpr const char* kDiode[] = {"p", "n"};
    static constexpr const char* kTwoPins[] = {"1", "2"};
    const std::uint32_t number = static_cast<std::uint32_t>(index);
    const char* const* names = nullptr;
    std::size_t count = 0;
    switch (kind) {
    case ElemKind::Mosfet:
        if (index >= 4) return PinRole{PinRole::Kind::Extra, "", number - 3};
        names = kMosfet, count = 4;
        break;
    case ElemKind::Bjt:
        names = kBjt, count = 4;
        break;
    case ElemKind::Diode:
        names = kDiode, count = 2;
        break;
    case ElemKind::Resistor:
    case ElemKind::Capacitor:
    case ElemKind::Inductor:
    case ElemKind::Vsource:
    case ElemKind::Isource:
        names = kTwoPins, count = 2;
        break;
    case ElemKind::Instance:
        return PinRole{PinRole::Kind::Port, "", number};
    case ElemKind::Other:
        break;
    }
    if (index < count) return PinRole{PinRole::Kind::Fixed, names[index], 0};
    return PinRole{PinRole::Kind::Node, "", number + 1};
}

} // namespace spice::query
