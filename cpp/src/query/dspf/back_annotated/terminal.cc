#include "query/dspf/back_annotated/terminal.h"

#include <array>

#include "query/text.h"
#include "text/chars.h"

namespace spice::query::dspf {

namespace {

using std::string_view;

// The first letters that name each terminal of a type, from the first
using Letters = std::array<string_view, 4>;

// The default terminal names of an element type; null when the type has
// no rule
const Letters* letters_of(ElemKind kind, char letter) {
    static const Letters mos = {"d", "g", "s", "b"};
    static const Letters bjt = {"c", "b", "e", "s"};
    static const Letters two = {"ap", "mbcn", "s", ""};
    switch (kind) {
    case ElemKind::Mosfet: return &mos;
    case ElemKind::Bjt: return &bjt;
    case ElemKind::Resistor:
    case ElemKind::Capacitor:
    case ElemKind::Diode: return &two;
    case ElemKind::Other: return letter == 'j' ? &mos : nullptr;
    default: return nullptr;
    }
}

} // namespace

bool terminal_of(ElemKind kind, char letter, std::size_t pins, string_view pin,
                 std::size_t& terminal) {
    std::size_t number = 0;
    if (read_count(pin, number) && number >= 1) {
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

std::string terminal_names(ElemKind kind, char letter) {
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

} // namespace spice::query::dspf
