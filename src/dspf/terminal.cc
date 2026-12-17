// The default terminal names of a DSPF pin.
#include "dspf/terminal.h"

#include <array>

#include "text/chars.h"

namespace spice::dspf {

namespace {

using std::string_view;

// The first letters that name each terminal, from the first
using Letters = std::array<string_view, 4>;

// Null when the type has no rule
const Letters* letters_of(RecordKind kind, char letter) {
    static const Letters mos = {"d", "g", "s", "b"};
    static const Letters bjt = {"c", "b", "e", "s"};
    static const Letters two = {"ap", "mbcn", "s", ""};
    switch (kind) {
    case RecordKind::Mosfet: return &mos;
    case RecordKind::Bjt: return &bjt;
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Diode: return &two;
    case RecordKind::OtherElement: return letter == 'j' ? &mos : nullptr;
    default: return nullptr;
    }
}

} // namespace

bool terminal_number(string_view pin, std::size_t& number) {
    if (!pin.empty() && pin[0] == '+') pin.remove_prefix(1);
    if (pin.empty() || pin.size() > 9) return false;
    number = 0;
    for (const char c : pin) {
        if (c < '0' || c > '9') return false;
        number = number * 10 + static_cast<std::size_t>(c - '0');
    }
    return true;
}

bool terminal_of(RecordKind kind, char letter, std::size_t pins, string_view pin,
                 std::size_t& terminal) {
    std::size_t number = 0;
    if (terminal_number(pin, number) && number >= 1) {
        terminal = number - 1;
        return terminal < pins;
    }
    const Letters* letters = letters_of(kind, letter);
    if (letters == nullptr || pin.empty()) return false;
    const char first = ascii_lower(pin[0]);
    for (terminal = 0; terminal < letters->size(); ++terminal) {
        if ((*letters)[terminal].find(first) != string_view::npos) return terminal < pins;
    }
    return false;
}

std::string terminal_names(RecordKind kind, char letter) {
    const Letters* letters = letters_of(kind, letter);
    if (letters == nullptr) return "no default names (only terminal numbers)";
    std::string names;
    for (const string_view terminal : *letters) {
        if (terminal.empty()) break;
        if (!names.empty()) names += ", ";
        for (std::size_t k = 0; k < terminal.size(); ++k) {
            if (k > 0) names += " or ";
            names += static_cast<char>(terminal[k] - 'a' + 'A');
        }
    }
    return names;
}

} // namespace spice::dspf
