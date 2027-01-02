#include "view/kinds.h"

#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "text/chars.h"

namespace spice::view {

using std::size_t;
using std::string;
using std::string_view;

string_view without_bin(string_view model) {
    const size_t dot = model.find_last_not_of("0123456789");
    return dot != string_view::npos && dot > 0 && dot + 1 < model.size() && model[dot] == '.'
               ? model.substr(0, dot)
               : model;
}

namespace {

bool starts_with(string_view text, size_t at, string_view word) {
    return text.compare(at, word.size(), word) == 0;
}

bool has_one_of(string_view text, std::initializer_list<string_view> words) {
    return std::any_of(words.begin(), words.end(),
                       [&](string_view word) { return text.find(word) != string_view::npos; });
}
bool starts_with_one_of(string_view text, size_t at, std::initializer_list<string_view> words) {
    return std::any_of(words.begin(), words.end(),
                       [&](string_view word) { return starts_with(text, at, word); });
}

// `nmos`, `pfet`, `nch` at `at`: where the word ends, else 0
size_t transistor_word(string_view name, size_t at) {
    if (name[at] != 'n' && name[at] != 'p') return 0;
    for (string_view word : {"mosfet", "mos", "fet", "ch"}) {
        if (starts_with(name, at + 1, word)) return at + 1 + word.size();
    }
    return 0;
}

} // namespace

TransistorName transistor_in(string_view text) {
    const string name = ascii_lower(text);
    auto is_edge = [&](size_t k) {
        return k >= name.size() || name[k] == '_' || is_ascii_digit(name[k]);
    };
    char type = 0;
    for (size_t k = 0; k < name.size(); ++k) {
        const size_t end = transistor_word(name, k);
        if (end == 0) continue;
        if ((k == 0 || is_edge(k - 1)) && is_edge(end)) return {name[k], true};
        if (type == 0) type = name[k]; // (`lvtnfet`; but `launch` as well)
    }
    if (type != 0 || name.empty()) return {type, false};
    if (name[0] == 'n' || name[0] == 'p') return {name[0], false};
    if (starts_with_one_of(name, 0, {"mn", "mp"})) return {name[1], false};
    for (size_t k = 0; k < name.size(); ++k) { // `core_n`, `io_p_18`, `hvn20`, `modp`, `fet_n`
        if ((name[k] != 'n' && name[k] != 'p') || !is_edge(k + 1)) continue;
        size_t start = k;
        while (start > 0 && !is_edge(start - 1)) --start;
        const string_view before = string_view(name).substr(start, k - start);
        for (string_view one : {"", "m", "hv", "mv", "lv", "vt", "io", "mod", "mos", "fet"}) {
            if (before == one) return {name[k], false};
        }
    }
    return {};
}

bool is_other_device(string_view text) {
    const string name = ascii_lower(text);
    if (has_one_of(name, {"cap", "var"})) return true;
    if (transistor_in(name).is_word) return false; // (`nmos_rf_dnwell`)
    if (has_one_of(name, {"npn", "pnp", "bjt", "dio", "res", "mom", "mim"})) return true;
    return starts_with_one_of(name, 0, {"n", "p"}) &&
           starts_with_one_of(name, 1, {"well", "poly", "plus", "diff", "tap", "jf", "and", "or"});
}

string_view other_device_in(string_view cell, size_t pins) {
    const string name = ascii_lower(cell);
    if (pins < 2 || pins > 4) return "";
    auto has_word = [&](std::initializer_list<string_view> words) {
        for (size_t k = 0; k < name.size(); ++k) {
            if ((k == 0 || name[k - 1] == '_') && starts_with_one_of(name, k, words)) return true;
        }
        return false;
    };
    if (pins > 2 && has_word({"npn", "vnpn"})) return "npn";
    if (pins > 2 && has_word({"pnp", "vpnp"})) return "pnp";
    if (pins > 3) return "";
    if (has_word({"cap", "mom", "cmom", "fmom", "cfmom", "rtmom", "crtmom", "mim", "cmim", "moscap",
                  "nmoscap", "pmoscap", "var", "nvar", "vpp"})) {
        return "capacitor";
    }
    if (has_word({"rpp", "rnp", "rno", "rpo", "rnw", "rph", "rhi", "rup", "rhr", "rls", "rsil",
                  "res_", "res1", "res2", "res3", "ppoly", "npoly"})) {
        return "resistor";
    }
    if (name == "res" ||
        (starts_with(name, 0, "rm") && name.size() > 2 && is_ascii_digit(name[2]))) {
        return "resistor";
    }
    if (has_word({"dio", "ndio", "pdio", "dndio", "esddio"})) return "diode";
    return has_word({"ind", "spiral"}) ? "inductor" : "";
}

Measure measure_in(string_view param) {
    auto is_one_of = [&](std::initializer_list<string_view> names) {
        return std::any_of(names.begin(), names.end(),
                           [&](string_view name) { return equals_ignore_case(name, param); });
    };
    switch (param.empty() ? ' ' : ascii_lower(param[0])) {
    case 'w':
        return is_one_of({"w", "wr", "wf", "wt", "wtot", "width"}) ? Measure::Width : Measure::None;
    case 'l': return is_one_of({"l", "lr", "lf", "lg", "length"}) ? Measure::Length : Measure::None;
    case 'n':
        return is_one_of({"nfin", "nfins"})                                    ? Measure::Fins
               : is_one_of({"nf", "nr", "ng", "nfing", "nfinger", "nfingers"}) ? Measure::Fingers
                                                                               : Measure::None;
    case 'f':
        return is_one_of({"fins"})      ? Measure::Fins
               : is_one_of({"fingers"}) ? Measure::Fingers
                                        : Measure::None;
    case 'm': return is_one_of({"m", "multi", "mult", "mf"}) ? Measure::Times : Measure::None;
    default: return Measure::None;
    }
}

// (the list is also in editors/workbench/circuit/media/words.js)
bool is_layout(string_view param) {
    static const std::unordered_set<string> kAll = {
        "ad", "as", "pd", "ps", "nrd", "nrs", "sa", "sb", "sd", "sc", "sca", "scb", "scc", "sapb",
        "sbpb", "rdc", "rsc", "geo", "lpe", "dfm_flag",
        // of newer processes: distances to the neighbours, `sa1`, `spa2`, `sodx1`
        "sw", "spa", "spb", "spba", "sap", "spmt", "spomt", "spbmt", "sodx", "sodxa", "sodxb",
        "sody", "sodya", "sodyb", "sodym", "enx", "eny", "rex", "rey"};
    while (!param.empty() && is_ascii_digit(param.back())) param.remove_suffix(1);
    return kAll.count(ascii_lower(param)) != 0;
}

bool is_transistor(string_view kind) { return kind == "nmos" || kind == "pmos"; }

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

namespace {
using Pins = std::vector<std::vector<string_view>>; // the names of each, the short one first

const Pins& pins_of(string_view kind) {
    static const Pins mos = {{"d", "drain", "nd"},
                             {"g", "gate", "ng"},
                             {"s", "source", "ns"},
                             {"b", "bulk", "body", "sub", "nb"}};
    static const Pins bipolar = {
        {"c", "collector"}, {"b", "base"}, {"e", "emitter"}, {"s", "sub", "substrate"}};
    static const Pins diode = {{"p", "plus", "anode"}, {"n", "minus", "cathode"}}, none;
    if (is_transistor(kind)) return mos;
    if (kind == "npn" || kind == "pnp") return bipolar;
    return kind == "diode" ? diode : none;
}
bool is_named(const std::vector<string_view>& names, string_view pin) {
    return std::any_of(names.begin(), names.end(),
                       [&](string_view name) { return equals_ignore_case(name, pin); });
}
} // namespace

string_view usual_pin(string_view kind, size_t place) {
    const Pins& all = pins_of(kind);
    return place < all.size() ? all[place].front() : "";
}

bool is_in_place(string_view kind, size_t place, string_view pin) {
    const Pins& all = pins_of(kind);
    return place < all.size() && is_named(all[place], pin);
}

bool is_out_of_place(string_view kind, size_t place, string_view pin) {
    const Pins& all = pins_of(kind);
    if (place >= all.size() || is_named(all[place], pin)) {
        return false; // (the wells of a transistor come after its pins)
    }
    return std::any_of(all.begin(), all.end(),
                       [&](const auto& names) { return is_named(names, pin); });
}

char rail_in(string_view net) {
    const string name = ascii_lower(net);
    auto has = [&](std::initializer_list<const char*> words) {
        for (const char* word : words) {
            if (name.find(word) != string::npos) return true;
        }
        return false;
    };
    const bool is_ground = name == "0" || has({"gnd", "vss"}),
               is_power = has({"vdd", "vcc", "vpwr"});
    if (is_ground == is_power) return 0;
    // `vdd_ok`, `en_vddio`: a signal about a supply
    size_t start = 0;
    while (start < name.size()) {
        const size_t end = std::min(name.find('_', start), name.size());
        const string word = name.substr(start, end - start);
        for (const char* signal :
             {"ok",    "good",  "en",  "enable", "sel", "det",  "present", "pd",   "pu",
              "b",     "n",     "bar", "sense",  "ref", "mode", "ctl",     "ctrl", "rdy",
              "ready", "valid", "uv",  "ov",     "por", "div",  "mon"}) {
            if (word == signal) return 0;
        }
        start = end + 1;
    }
    return is_power ? 'p' : 'n';
}

End end_of(string_view kind, size_t pin) {
    if (is_transistor(kind)) {
        return pin == 1 ? Gates : pin < 3 ? Drives : Bulks; // (the wells around it too)
    }
    if (kind == "jfet" || kind == "bjt" || kind == "npn" || kind == "pnp") {
        return pin == 1 ? Gates : pin == 3 ? Bulks : pin < 3 ? Drives : Passives;
    }
    if (kind == "vsource" || kind == "isource" || kind == "port") return Drives;
    if (kind == "e" || kind == "g" || kind == "f" || kind == "h") return pin < 2 ? Drives : Gates;
    return kind == "instance" ? Unknowns : Passives;
}

} // namespace spice::view
