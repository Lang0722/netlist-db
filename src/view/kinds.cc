#include "view/kinds.h"

#include <unordered_map>

#include "text/chars.h"

namespace spice::view {

using signal::Does;
using std::size_t;
using std::string_view;

string_view word_of(const DeviceKind& kind, string_view line) {
    switch (kind.line) {
    case RecordKind::Mosfet: return kind.type == 'p' ? "pmos" : "nmos";
    case RecordKind::Bjt: return kind.type == 'p' ? "pnp" : kind.type == 'n' ? "npn" : "bjt";
    case RecordKind::SubcktCall: return kind.does == Does::Cell ? "" : "instance";
    case RecordKind::Resistor: return "resistor";
    case RecordKind::Capacitor: return "capacitor";
    case RecordKind::Inductor: return "inductor";
    case RecordKind::VoltageSource: return "vsource";
    case RecordKind::CurrentSource: return "isource";
    case RecordKind::Port: return "port";
    case RecordKind::Jfet: return "jfet";
    case RecordKind::Diode: return "diode";
    default: break;
    }
    static constexpr string_view kLetters = "abcdefghijklmnopqrstuvwxyz";
    const size_t letter = line.empty() ? string_view::npos : kLetters.find(ascii_lower(line[0]));
    return letter == string_view::npos ? "other" : kLetters.substr(letter, 1);
}

string_view words_for(string_view kind) {
    static const std::unordered_map<string_view, string_view> kWords = {
        {"", "block"},
        {"b", "buffer (IBIS)"},
        {"bjt", "bipolar transistor"},
        {"block", "block"},
        {"capacitor", "capacitor"},
        {"diode", "diode"},
        {"e", "voltage-controlled voltage source"},
        {"f", "current-controlled current source"},
        {"g", "voltage-controlled current source"},
        {"h", "current-controlled voltage source"},
        {"inductor", "inductor"},
        {"instance", "block"},
        {"isource", "current source"},
        {"jfet", "JFET"},
        {"k", "coupled inductors"},
        {"mosfet", "MOS transistor"},
        {"nmos", "NMOS transistor"},
        {"npn", "NPN transistor"},
        {"pmos", "PMOS transistor"},
        {"pnp", "PNP transistor"},
        {"port", "signal port"},
        {"resistor", "resistor"},
        {"s", "S-parameter element"},
        {"t", "transmission line"},
        {"u", "transmission line"},
        {"vsource", "voltage source"},
        {"w", "transmission line"},
    };
    const auto words = kWords.find(kind);
    return words == kWords.end() ? "element" : words->second;
}

End end_of(const DeviceKind& kind, size_t pin) {
    switch (kind.line) {
    case RecordKind::Mosfet:
        return pin == kGate ? Gates : pin <= kSource ? Drives : Bulks; // (the wells around it too)
    case RecordKind::Bjt:
    case RecordKind::Jfet:
        return pin == kGate ? Gates : pin <= kSource ? Drives : pin == kBulk ? Bulks : Passives;
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource:
    case RecordKind::Port: return Drives;
    case RecordKind::ControlledSource: return pin < 2 ? Drives : Gates;
    case RecordKind::SubcktCall: return Unknowns;
    default: return Passives;
    }
}

} // namespace spice::view
