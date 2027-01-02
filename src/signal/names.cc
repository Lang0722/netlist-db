#include "signal/names.h"

#include <algorithm>
#include <initializer_list>
#include <string>
#include <unordered_set>
#include <vector>

#include "spice/netlist.h"
#include "text/chars.h"

namespace spice::signal {

using std::size_t;
using std::string;
using std::string_view;
using Words = std::initializer_list<string_view>;

string_view without_bin(string_view model) {
    const size_t dot = model.find_last_not_of("0123456789");
    return dot != string_view::npos && dot > 0 && dot + 1 < model.size() && model[dot] == '.'
               ? model.substr(0, dot)
               : model;
}

// ------------------------------------------------- the devices of design kits

namespace { // (here all names are in lower case)

bool is_at(string_view text, size_t at, string_view word) {
    return text.compare(at, word.size(), word) == 0;
}
bool is_one_at(string_view text, size_t at, Words words) {
    return std::any_of(words.begin(), words.end(),
                       [&](string_view word) { return is_at(text, at, word); });
}
bool has_any(string_view text, Words words) {
    return std::any_of(words.begin(), words.end(),
                       [&](string_view word) { return text.find(word) != string_view::npos; });
}
// A part of the name starts with one of `words`: the first part, or one after a `_`
bool has_part(string_view name, Words words) {
    for (size_t k = 0; k < name.size(); ++k) {
        if ((k == 0 || name[k - 1] == '_') && is_one_at(name, k, words)) return true;
    }
    return false;
}

// `cap`, `mom`, `mim` or `var` at the end of a part of the name or before a digit (`mimcap_2p0`,
// `cfmom2t`, `mosvar`), and not at the start of another word (`capture_ff`, `variable`)
bool is_capacitor(string_view name) {
    size_t words = 0; // (`mimcapa`)
    for (size_t k = 0; k + 3 <= name.size(); ++k) {
        if (!is_one_at(name, k, {"cap", "mom", "mim", "var"})) continue;
        ++words;
        if (k + 3 == name.size() || !is_ascii_letter(name[k + 3])) return true;
    }
    return words > 1 || has_any(name, {"capacitor", "varactor", "varicap"}) ||
           has_part(name, {"nvar", "pvar"});
}

// `res` in the same way, or at the start of a part that is no other word (`reset`, `response`); and
// what the kits call a resistor by its layer
bool is_resistor(string_view name) {
    for (size_t k = name.find("res"); k != string_view::npos; k = name.find("res", k + 1)) {
        const string_view rest = name.substr(k + 3);
        if (rest.empty() || !is_ascii_letter(rest[0]) || is_at(rest, 0, "istor")) return true;
        if ((k == 0 || name[k - 1] == '_') &&
            !is_one_at(rest, 0,
                       {"et", "pon", "yn", "ult", "olv", "erv", "ca", "am", "t", "idue", "um"})) {
            return true;
        }
    }
    // (`rm1`, `rm1_m`: a metal)
    return (name.size() > 2 && is_at(name, 0, "rm") && is_ascii_digit(name[2])) ||
           has_part(name, {"rpp", "rnp", "rpo", "rno", "rnw", "rpw", "rup", "rhi", "rhr", "rph",
                           "rls", "rsil", "npoly", "ppoly", "nplus", "pplus", "nwell", "pwell"});
}

// `ndio_mac`, `photodiode`, `dnwpsub`, and not `radio_tx` or `audio_amp`
bool is_diode(string_view name) {
    for (size_t k = name.find("dio"); k != string_view::npos; k = name.find("dio", k + 1)) {
        const string_view before = name.substr(0, k), rest = name.substr(k + 3);
        const auto ends_with = [&](string_view word) {
            return before.size() >= word.size() && is_at(before, before.size() - word.size(), word);
        };
        if (ends_with("ra") || ends_with("au") || ends_with("stu")) continue;
        if (rest.empty() || !is_ascii_letter(rest[0]) || is_at(rest, 0, "de")) return true;
    }
    return has_part(name, {"dnw", "dpw"});
}

// Where the word `nmos`, `pfet`, `nch`, ... at `at` ends; 0 for no such word
size_t transistor_word(string_view name, size_t at) {
    if (name[at] != 'n' && name[at] != 'p') return 0;
    for (string_view word : {"mosfet", "mos", "fet", "ch"}) {
        if (is_at(name, at + 1, word)) return at + 1 + word.size();
    }
    return 0;
}

DeviceName mosfet(char type, bool is_sure) { return {RecordKind::Mosfet, type, is_sure}; }

// The MOSFET that has the name, if it is one
DeviceName mosfet_in(string_view name) {
    const auto is_edge = [&](size_t k) { // (`.`: the number of a bin is behind it)
        return k >= name.size() || name[k] == '_' || name[k] == '.' || is_ascii_digit(name[k]);
    };
    char inside = 0; // (`lvtnfet`; but also `launch`)
    for (size_t k = 0; k < name.size(); ++k) {
        const size_t end = transistor_word(name, k);
        if (end == 0) continue;
        if ((k == 0 || is_edge(k - 1)) && is_edge(end)) return mosfet(name[k], true);
        if (inside == 0) inside = name[k];
    }
    if (inside != 0) return mosfet(inside, false);
    if (starts_with_any(name, "np")) return mosfet(name[0], false);
    if (is_one_at(name, 0, {"mn", "mp"})) return mosfet(name[1], false);
    // `core_n`, `io_p_18`, `hvn20`, `g45n1svt`, `fet_n`
    for (size_t k = 1; k < name.size(); ++k) {
        if ((name[k] != 'n' && name[k] != 'p') || !is_edge(k + 1)) continue;
        size_t start = k;
        while (start > 0 && !is_edge(start - 1)) --start;
        const string_view before = name.substr(start, k - start);
        if (before.empty() ||
            is_one_of(before, {"m", "hv", "mv", "lv", "vt", "io", "mod", "mos", "fet"})) {
            return mosfet(name[k], false);
        }
    }
    return {};
}

} // namespace

DeviceName device_in(string_view text) {
    const string name = ascii_lower(text);
    // (also one that is made of a transistor: `nmoscap`)
    if (is_capacitor(name)) return {RecordKind::Capacitor, 0, false};
    const DeviceName transistor = mosfet_in(name);
    if (transistor.is_sure) return transistor; // (`nmos_rf_dnwell`)
    if (has_any(name, {"npn", "pnp"})) {
        return {RecordKind::Bjt, has_any(name, {"pnp"}) ? 'p' : 'n', false};
    }
    if (is_resistor(name)) return {RecordKind::Resistor, 0, false};
    if (is_diode(name)) return {RecordKind::Diode, 0, false};
    if (has_part(name, {"ind", "spiral"})) return {RecordKind::Inductor, 0, false};
    // `nand2`, `port_mux`, `ptap`: it begins with the letter of a type, and is another cell
    const bool is_other =
        has_any(name, {"bjt"}) ||
        (starts_with_any(name, "np") && is_one_at(name, 1, {"and", "or", "tap", "diff", "jf"}));
    return is_other ? DeviceName{} : transistor;
}

char transistor_type(string_view model) { return mosfet_in(ascii_lower(model)).type; }

// -------------------------------------------------------- sizes, pins and nets

DeviceSize size_in(string_view param) {
    switch (param.empty() ? ' ' : ascii_lower(param[0])) { // (most are none of these)
    case 'w':
        if (is_one_of(param, {"w", "wr", "wf", "wt", "wtot", "width"})) return DeviceSize::Width;
        break;
    case 'l':
        if (is_one_of(param, {"l", "lr", "lf", "lg", "length"})) return DeviceSize::Length;
        break;
    case 'n':
        if (is_one_of(param, {"nfin", "nfins"})) return DeviceSize::Fins;
        if (is_one_of(param, {"nf", "nr", "ng", "nfing", "nfinger", "nfingers"})) {
            return DeviceSize::Fingers;
        }
        break;
    case 'f':
        if (is_one_of(param, {"fins"})) return DeviceSize::Fins;
        if (is_one_of(param, {"fingers"})) return DeviceSize::Fingers;
        break;
    case 'm':
        if (is_one_of(param, {"m", "multi", "mult", "mf"})) return DeviceSize::Times;
        break;
    default: break;
    }
    return DeviceSize::None;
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

namespace {

using Pins = std::vector<std::vector<string_view>>; // the names of each, the short one first

// Of a device whose pins differ
const Pins& pins_of(RecordKind device) {
    static const Pins mosfet = {{"d", "drain", "nd"},
                                {"g", "gate", "ng"},
                                {"s", "source", "ns"},
                                {"b", "bulk", "body", "sub", "nb"}};
    static const Pins bipolar = {
        {"c", "collector"}, {"b", "base"}, {"e", "emitter"}, {"s", "sub", "substrate"}};
    static const Pins diode = {{"p", "plus", "anode"}, {"n", "minus", "cathode"}}, none;
    switch (device) {
    case RecordKind::Mosfet:
    case RecordKind::Jfet: return mosfet;
    case RecordKind::Bjt: return bipolar;
    case RecordKind::Diode: return diode;
    default: return none;
    }
}

} // namespace

string_view usual_pin(RecordKind device, size_t place) {
    switch (device) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor:
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource:
    case RecordKind::Port: return place == 0 ? "1" : place == 1 ? "2" : "";
    default: break;
    }
    const Pins& pins = pins_of(device);
    return place < pins.size() ? pins[place].front() : string_view();
}

size_t place_of_pin(RecordKind device, string_view port) {
    const Pins& pins = pins_of(device);
    for (size_t place = 0; place < pins.size(); ++place) {
        for (string_view name : pins[place]) {
            if (equals_ignore_case(name, port)) return place;
        }
    }
    return kNoPlace;
}

namespace {

// `n_vdd_m3_s`: what Calibre calls the piece of the net `vdd` at the source of `m3`
bool is_piece(string_view name) {
    const size_t last = name.rfind('_');
    return is_at(name, 0, "n_") && std::count(name.begin(), name.end(), '_') >= 3 &&
           is_one_of(name.substr(last + 1), {"d", "g", "s", "b", "c", "e", "n", "p", "pos", "neg"});
}

} // namespace

char supply_type(string_view net) {
    if (is_ground_name(net)) return 'n';
    string name = ascii_lower(net);
    if (is_piece(name)) name = name.substr(2, name.rfind('_') - 2);
    const bool is_ground = has_any(name, {"gnd", "vss", "vee"});
    if (is_ground == has_any(name, {"vdd", "vcc", "vpwr", "vpp", "vbat", "pwr"})) return 0;
    // `vdd_ok`, `en_vddio`, `vdd18_sel<2>`: a signal about a supply
    size_t start = 0;
    while (start < name.size()) {
        const size_t end = std::min(name.find_first_of("_<[", start), name.size());
        if (is_one_of(string_view(name).substr(start, end - start),
                      {"ok",   "good", "en",    "enable", "sel",   "det", "present", "pd",
                       "pu",   "b",    "n",     "bar",    "sense", "ref", "mode",    "ctl",
                       "ctrl", "rdy",  "ready", "valid",  "uv",    "ov",  "por",     "div",
                       "mon",  "on",   "off",   "up",     "dn"})) {
            return 0;
        }
        start = end + 1;
    }
    return is_ground ? 'n' : 'p';
}

} // namespace spice::signal
