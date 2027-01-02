#include "signal/kinds.h"

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <string>

#include "text/chars.h"

namespace spice::signal {

namespace {

using std::size_t;
using std::string;
using std::string_view;
using Words = std::initializer_list<string_view>;

bool is_at(string_view text, size_t at, string_view word) {
    return text.compare(at, word.size(), word) == 0;
}

bool has_any(string_view text, Words words) {
    return std::any_of(words.begin(), words.end(),
                       [&](string_view word) { return text.find(word) != string_view::npos; });
}

// A part of the name starts with one of `words`: the first part, or one after a `_`
bool has_part(string_view name, Words words) {
    for (size_t k = 0; k < name.size(); ++k) {
        if (k > 0 && name[k - 1] != '_') continue;
        for (string_view word : words) {
            if (is_at(name, k, word)) return true;
        }
    }
    return false;
}

// Where the word `nmos`, `pfet`, `nch`, ... at `at` ends; 0 for no such word
size_t transistor_word(string_view name, size_t at) {
    if (name[at] != 'n' && name[at] != 'p') return 0;
    for (string_view word : {"mosfet", "mos", "fet", "ch"}) {
        if (is_at(name, at + 1, word)) return at + 1 + word.size();
    }
    return 0;
}

// `cap`, `mom` or `mim` at the end of a part of the name or before a digit (`mimcap_2p0`,
// `cfmom2t`), and not at the start of another word (`capture_ff`)
bool is_capacitor(string_view name) {
    size_t words = 0; // (`mimcapa`)
    for (size_t k = 0; k + 3 <= name.size(); ++k) {
        if (!is_one_of(name.substr(k, 3), {"cap", "mom", "mim"})) continue;
        ++words;
        if (k + 3 == name.size() || !is_ascii_letter(name[k + 3])) return true;
    }
    return words > 1;
}

// `res` in the same way, or at the start of a part that is no other word (`reset`, `response`)
bool is_resistor(string_view name) {
    for (size_t k = name.find("res"); k != string_view::npos; k = name.find("res", k + 1)) {
        const string_view rest = name.substr(k + 3);
        if (rest.empty() || !is_ascii_letter(rest[0]) || is_at(rest, 0, "istor")) return true;
        if (k > 0 && name[k - 1] != '_') continue;
        const Words others = {"et", "pon", "yn", "ult",  "olv", "erv",
                              "ca", "am",  "t",  "idue", "um"};
        if (std::none_of(others.begin(), others.end(),
                         [&](string_view other) { return is_at(rest, 0, other); })) {
            return true;
        }
    }
    return false;
}

// The name of a device of a PDK that is no transistor, by the parts of its name
Does other_device(string_view name, size_t pins) {
    // (a capacitor has its two pins, and up to three of shields and wells)
    if (pins <= 5 && (is_capacitor(name) || has_part(name, {"nvar", "pvar", "var"}))) {
        return Does::Couple;
    }
    if (pins <= 3 &&
        (is_resistor(name) ||
         has_part(name, {"rpp", "rnp", "rpo", "rno", "rnw", "rpw", "rup", "rhi", "rph", "rls",
                         "rsil", "npoly", "ppoly", "nplus", "pplus", "nwell", "pwell"}))) {
        return Does::Join;
    }
    // `rm1`, `rm1_m`: a metal
    if (pins <= 3 && name.size() > 2 && is_at(name, 0, "rm") && is_ascii_digit(name[2])) {
        return Does::Join;
    }
    if (pins <= 3 && (has_any(name, {"dio"}) || has_part(name, {"dnw", "dpw"}))) {
        return Does::Clamp;
    }
    if (pins <= 4 && has_part(name, {"ind", "spiral"})) return Does::Join;
    return Does::Unknown;
}

// The kind of line that has such a device
RecordKind line_of(Does does, string_view name) {
    switch (does) {
    case Does::Couple: return RecordKind::Capacitor;
    case Does::Clamp: return RecordKind::Diode;
    case Does::Join:
        return has_part(name, {"ind", "spiral"}) ? RecordKind::Inductor : RecordKind::Resistor;
    default: return RecordKind::SubcktCall;
    }
}

// Whether the line gives a width, a length or a number of fins, as that of a transistor does
bool has_size(const Device& device) {
    const auto is_size = [](string_view name) {
        return is_one_of(name, {"w", "wr", "wf", "wt", "wtot", "width", "l", "lr", "lg", "length",
                                "nfin", "nfins", "fins"});
    };
    return std::any_of(device.params.begin(), device.params.end(),
                       [&](const Param& p) { return is_size(p.name); }) ||
           std::any_of(device.expressions.begin(), device.expressions.end(),
                       [&](const Expression& e) { return is_size(e.name); });
}

DeviceKind transistor(char type, size_t pins, RecordKind line = RecordKind::Mosfet) {
    DeviceKind kind;
    kind.does = Does::Switch;
    kind.type = type;
    kind.line = line;
    kind.first = kDrain;
    kind.gate = kGate;
    kind.second = kSource;
    if (pins > kBulk) kind.body = kBulk;
    return kind;
}

// An X line with no subckt: the name of it is the `model` of the line
DeviceKind black_box(string_view model, const Device& device) {
    const size_t pins = device.nodes.size();
    const string name = ascii_lower(model);
    DeviceKind kind;
    bool is_sure = false;
    const char type = transistor_type(name, is_sure);
    if (type != 0 && is_sure && pins >= 3) return transistor(type, pins);
    if (pins >= 3 && has_any(name, {"npn", "pnp"})) {
        return transistor(name.find("pnp") != string::npos ? 'p' : 'n', pins, RecordKind::Bjt);
    }
    if (pins < 2) return kind;
    kind.does = other_device(name, pins);
    kind.line = line_of(kind.does, name);
    if (kind.does == Does::Unknown && type != 0 && pins >= 3 && pins <= 7 && has_size(device)) {
        return transistor(type, pins);
    }
    return kind;
}

// `n_vdd_m3_s`: what Calibre calls the piece of the net `vdd` at the source of `m3`
bool is_piece(string_view name) {
    const size_t last = name.rfind('_');
    return is_at(name, 0, "n_") && std::count(name.begin(), name.end(), '_') >= 3 &&
           is_one_of(name.substr(last + 1), {"d", "g", "s", "b", "c", "e", "n", "p", "pos", "neg"});
}

// The type of the card of a transistor; without a card the name tells it
char type_of(const Circuit& circuit, const Device& device) {
    if (device.model == kNoId) return 0;
    const ModelCard& model = circuit.models[device.model];
    switch (model.type()) {
    case ModelType::Nmos:
    case ModelType::Npn:
    case ModelType::Njf: return 'n';
    case ModelType::Pmos:
    case ModelType::Pnp:
    case ModelType::Pjf: return 'p';
    default: break;
    }
    bool is_sure = false;
    if (ascii_lower(model.name).find("pnp") != string::npos) return 'p';
    return transistor_type(model.name, is_sure);
}

} // namespace

char transistor_type(string_view text, bool& is_sure) {
    const string name = ascii_lower(text);
    const auto is_edge = [&](size_t k) {
        return k >= name.size() || name[k] == '_' || name[k] == '.' || is_ascii_digit(name[k]);
    };
    is_sure = false;
    if (name.empty()) return 0;
    char inside = 0; // (`lvtnfet`; but also `launch`)
    for (size_t k = 0; k < name.size(); ++k) {
        const size_t end = transistor_word(name, k);
        if (end == 0) continue;
        if ((k == 0 || is_edge(k - 1)) && is_edge(end)) {
            is_sure = true;
            return name[k];
        }
        if (inside == 0) inside = name[k];
    }
    if (inside != 0) return inside;
    if (name[0] == 'n' || name[0] == 'p') return name[0];
    if (is_at(name, 0, "mn") || is_at(name, 0, "mp")) return name[1];
    // `core_n`, `io_p_18`, `hvn20`, `g45n1svt`
    for (size_t k = 1; k < name.size(); ++k) {
        if ((name[k] != 'n' && name[k] != 'p') || !is_edge(k + 1)) continue;
        size_t start = k;
        while (start > 0 && !is_edge(start - 1)) --start;
        const string_view before = string_view(name).substr(start, k - start);
        if (before.empty() || is_one_of(before, {"m", "hv", "mv", "lv", "io", "mod", "mos"})) {
            return name[k];
        }
    }
    return 0;
}

DeviceKind kind_of(const Circuit& circuit, const Device& device) {
    DeviceKind kind;
    const size_t pins = device.nodes.size();
    kind.line = device.line->kind();
    switch (kind.line) {
    case RecordKind::Mosfet:
    case RecordKind::Bjt:
    case RecordKind::Jfet:
        if (pins >= 3) return transistor(type_of(circuit, device), pins, kind.line);
        break;
    case RecordKind::Resistor: kind.does = Does::Join; break;
    case RecordKind::Inductor: kind.does = pins == 2 ? Does::Join : Does::Unknown; break;
    case RecordKind::Capacitor: kind.does = Does::Couple; break;
    case RecordKind::Diode: kind.does = Does::Clamp; break;
    case RecordKind::VoltageSource:
    case RecordKind::Port: kind.does = Does::Hold; break;
    case RecordKind::CurrentSource: kind.does = Does::Feed; break;
    case RecordKind::ControlledSource: kind.does = Does::Follow; break;
    case RecordKind::MutualInductor: kind.does = Does::Nothing; break;
    case RecordKind::SubcktCall:
        if (device.model != kNoId) return black_box(circuit.models[device.model].name, device);
        break;
    default: break;
    }
    if (kind.does != Does::Nothing && pins < 2) kind.does = Does::Unknown;
    return kind;
}

string_view terminal_name(const DeviceKind& kind, size_t place) {
    if (kind.does != Does::Switch) return {};
    const bool is_bipolar = kind.line == RecordKind::Bjt;
    if (place == kind.first) return is_bipolar ? "c" : "d";
    if (place == kind.gate) return is_bipolar ? "b" : "g";
    if (place == kind.second) return is_bipolar ? "e" : "s";
    if (place == kind.body) return is_bipolar ? "s" : "b";
    return {};
}

char supply_type(string_view net) {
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
