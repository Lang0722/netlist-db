#include "kinds.h"

#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "text/chars.h"

namespace view {

using spice::ascii_lower;
using std::size_t;
using std::string;
using std::string_view;

string_view without_bin(string_view model) {
    const size_t dot = model.find_last_not_of("0123456789");
    return dot != string_view::npos && dot > 0 && dot + 1 < model.size() && model[dot] == '.' ? model.substr(0, dot) : model;
}

char polarity_in(string_view name) {
    const string lower = ascii_lower(name);
    for (size_t k = 0; k + 2 < lower.size(); ++k) {
        if (lower[k] != 'n' && lower[k] != 'p') continue;
        for (const char* word : {"mos", "fet", "ch"}) {
            if (lower.compare(k + 1, string_view(word).size(), word) == 0) return lower[k];
        }
    }
    return 0;
}

string_view device_in(string_view cell, size_t pins, bool has_size) {
    const string name = ascii_lower(cell);
    if (pins < 2 || pins > 4) return "";
    auto is_digit = [&](size_t k) { return k < name.size() && spice::is_ascii_digit(name[k]); };
    auto is_start = [&](size_t k) { return k == 0 || name[k - 1] == '_' || is_digit(k - 1); }; // of a word
    auto starts_with = [&](size_t k, string_view word) { return name.compare(k, word.size(), word) == 0; };
    if (pins == 4) {
        for (size_t k = 0; k + 2 < name.size(); ++k) {
            if (name[k] != 'n' && name[k] != 'p') continue;
            if (!is_start(k) && !(has_size && std::strchr("tvg", name[k - 1]) != nullptr)) continue; // `lvtnfet`
            for (string_view word : {"mos", "fet", "ch"}) {
                const size_t end = k + 1 + word.size();
                if (!starts_with(k + 1, word) || starts_with(end, "cap")) continue;
                if (end == name.size() || name[end] == '_' || is_digit(end) || has_size) return name[k] == 'n' ? "nmos" : "pmos";
            }
        }
        if (has_size && (starts_with(0, "n_") || (name[0] == 'n' && is_digit(1)))) return "nmos";
        if (has_size && (starts_with(0, "p_") || (name[0] == 'p' && is_digit(1)))) return "pmos";
    }
    auto has_word = [&](std::initializer_list<string_view> words) {
        for (size_t k = 0; k < name.size(); ++k) {
            if (k != 0 && name[k - 1] != '_') continue;
            for (string_view word : words) if (starts_with(k, word)) return true;
        }
        return false;
    };
    if (pins > 2 && has_word({"npn", "vnpn"})) return "npn";
    if (pins > 2 && has_word({"pnp", "vpnp"})) return "pnp";
    if (pins > 3) return "";
    if (has_word({"cap", "mom", "cmom", "fmom", "cfmom", "rtmom", "crtmom", "mim", "cmim", "moscap", "nmoscap", "pmoscap", "var", "nvar", "vpp"})) return "capacitor";
    if (has_word({"rpp", "rnp", "rno", "rpo", "rnw", "rph", "rhi", "rup", "rhr", "rls", "rsil", "res_", "res1", "res2", "res3", "ppoly", "npoly"})) return "resistor";
    if (name == "res" || (starts_with(0, "rm") && is_digit(2))) return "resistor";
    if (has_word({"dio", "ndio", "pdio", "dndio", "esddio"})) return "diode";
    return has_word({"ind", "spiral"}) ? "inductor" : "";
}

bool is_transistor(string_view kind) { return kind == "nmos" || kind == "pmos"; }

namespace {
using Pins = std::vector<std::vector<string_view>>; // the names of each, the short one first

const Pins& pins_of(string_view kind) {
    static const Pins mos = {{"d", "drain"}, {"g", "gate"}, {"s", "source"}, {"b", "bulk", "body", "sub"}};
    static const Pins bipolar = {{"c", "collector"}, {"b", "base"}, {"e", "emitter"}, {"s", "sub", "substrate"}};
    static const Pins diode = {{"p", "plus", "anode"}, {"n", "minus", "cathode"}}, none;
    if (is_transistor(kind)) return mos;
    if (kind == "npn" || kind == "pnp") return bipolar;
    return kind == "diode" ? diode : none;
}
} // namespace

string_view usual_pin(string_view kind, size_t place) {
    const Pins& all = pins_of(kind);
    return place < all.size() ? all[place].front() : "";
}

bool is_out_of_place(string_view kind, size_t place, string_view pin) {
    const Pins& all = pins_of(kind);
    const auto is_one = [&](size_t k) { return std::any_of(all[k].begin(), all[k].end(), [&](string_view name) { return spice::equals_ignore_case(name, pin); }); };
    if (place < all.size() && is_one(place)) return false; // (as nearly always)
    for (size_t k = 0; k < all.size(); ++k) if (is_one(k)) return true;
    return false;
}

char rail_in(string_view net) {
    const string name = ascii_lower(net);
    auto has = [&](std::initializer_list<const char*> words) {
        for (const char* word : words) if (name.find(word) != string::npos) return true;
        return false;
    };
    const bool is_ground = name == "0" || has({"gnd", "vss"}), is_power = has({"vdd", "vcc", "vpwr"});
    if (is_ground == is_power) return 0;
    // `vdd_ok`, `en_vddio`: a signal about a supply
    size_t start = 0;
    while (start < name.size()) {
        const size_t end = std::min(name.find('_', start), name.size());
        const string word = name.substr(start, end - start);
        for (const char* signal : {"ok", "good", "en", "enable", "sel", "det", "present", "pd", "pu", "b", "n", "bar", "sense", "ref", "mode", "ctl", "ctrl", "rdy", "ready", "valid", "uv", "ov", "por", "div", "mon"}) {
            if (word == signal) return 0;
        }
        start = end + 1;
    }
    return is_power ? 'p' : 'n';
}

End end_of(string_view kind, size_t pin) {
    if (is_transistor(kind) || kind == "mosfet" || kind == "jfet" || kind == "bjt" || kind == "npn" || kind == "pnp") {
        return pin == 1 ? Gates : pin == 3 ? Bulks : pin < 3 ? Drives : Passives;
    }
    if (kind == "vsource" || kind == "isource" || kind == "port") return Drives;
    if (kind == "e" || kind == "g" || kind == "f" || kind == "h") return pin < 2 ? Drives : Gates;
    return kind == "instance" ? Unknowns : Passives;
}

} // namespace view
