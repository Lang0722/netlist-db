// The readers of the values of each kind of element line.
#include "elab/element_values.h"

#include <algorithm>

#include "elab/source_t0.h"
#include "spice/levels.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;
using Form = ElementValue::Form;

void add(ElementValues& out, string_view name, const SourceFile& file, const Value& value,
         Form form = Form::Place) {
    out.values.push_back(ElementValue{name, value_ref(file, value), value.text(), form});
}

// The names of the values of a key that takes a list, in their order (decks `list_*`)
std::vector<string_view> list_names(RecordKind kind, string_view key) {
    switch (kind) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor:
        if (equals_ignore_case(key, "tc")) return {"tc1", "tc2"};
        break;
    case RecordKind::Mosfet:
        if (equals_ignore_case(key, "ic")) return {"vds", "vgs", "vbs"};
        break;
    case RecordKind::Bjt:
        if (equals_ignore_case(key, "ic")) return {"vbe", "vce"};
        break;
    case RecordKind::Jfet:
        if (equals_ignore_case(key, "ic")) return {"vds", "vgs"};
        break;
    case RecordKind::Multiport: // a T line (deck `t_mixed`)
        if (equals_ignore_case(key, "ic")) return {"v1", "i1", "v2", "i2"};
        break;
    default: break;
    }
    return {};
}

// (HSPICE ignores a fourth `ic` of an M line: deck `list_ic_m_four`.)
void add_keys(const ElementLine& line, const std::vector<KeyValue>& params, ElementValues& out) {
    for (std::size_t k = 0; k < params.size();) {
        const Span key = params[k].key;
        const std::vector<string_view> names = list_names(line.kind(), line.text(key));
        // (the values of one list have one key)
        for (std::size_t at = 0; k < params.size() && params[k].key.start == key.start; ++k, ++at) {
            if (names.empty() || at < names.size()) {
                add(out, names.empty() ? line.text(key) : names[at], *line.file, params[k].value,
                    Form::Key);
            }
        }
    }
}

// The last of each name (deck `elem_dup_kw`).
void add_last_keys(const ElementLine& line, const std::vector<KeyValue>& params,
                   ElementValues& out) {
    const auto first = static_cast<std::ptrdiff_t>(out.values.size());
    add_keys(line, params, out);
    for (auto at = out.values.begin() + first; at != out.values.end();) {
        const auto same_name = [&](const ElementValue& later) {
            return equals_ignore_case(later.name, at->name);
        };
        const bool again =
            !is_list_name(at->name) && std::any_of(at + 1, out.values.end(), same_name);
        at = again ? out.values.erase(at) : at + 1;
    }
}

void rcl_values(const ElementLine& line, CardFinder& cards, const InstancePath& path,
                ElementValues& out) {
    out.rcl = read_rcl_line(line, path, cards);
    const RclReading& reading = out.rcl;
    static constexpr string_view kValueNames[] = {"r", "c", "l"};
    std::size_t letter = line.kind() == RecordKind::Resistor   ? 0
                         : line.kind() == RecordKind::Capacitor ? 1
                                                                : 2;
    out.model = reading.model;
    if (reading.value.is_set() && !reading.model_after_value) {
        add(out, kValueNames[letter], *line.file, reading.value);
    }
    const RclPlaces& places = rcl_places(line.kind());
    const std::vector<Value>& words = line.passive().more_words;
    for (std::size_t k = reading.first_number, place = 0;
         k < words.size() && place < places.count; ++k, ++place) {
        add(out, places.names[place], *line.file, words[k]);
    }
    add_last_keys(line, line.passive().params, out);
}

void source_values(const ElementLine& line, ElementValues& out) {
    const Source& written = line.source();
    auto place = [&](string_view name, const Value& value) {
        if (value.is_set()) add(out, name, *line.file, value);
    };
    place("dc", written.dc);
    place("ac", written.ac_mag);
    place("acphase", written.ac_phase);
    out.function = written.func_name;
    out.function_text = written.func_text();
    for (std::size_t k = 0; k < written.func_values; ++k) {
        out.values.push_back(ElementValue{line.text(written.func_name), source_argument(line, k),
                                          written.func_args[k].written(), Form::Argument});
    }
    for (const KeyValue& kv : written.func_params) {
        add(out, line.text(kv.key), *line.file, kv.value, Form::ArgumentKey);
    }
    add_keys(line, written.params, out);
}

void model_element_values(const ElementLine& line, ElementValues& out) {
    const ModelElement& written = line.model_element();
    out.model = line.text(written.model);
    // The places after the model name: `pj` is of a D line only
    static constexpr string_view kPlaces[] = {"area", "pj"};
    const std::size_t places = line.kind() == RecordKind::Diode ? 2 : 1;
    for (std::size_t k = 0; k < std::min(places, written.positional.size()); ++k) {
        add(out, kPlaces[k], *line.file, written.positional[k]);
    }
    add_keys(line, written.params, out);
}

// The name of the number `k` of the line `written`; empty: HSPICE does not use it (decks
// `e_opamp_more`, `e_transformer_two`)
string_view number_name(const ControlledSource& written, std::size_t k) {
    using Form = ControlledSource::Form;
    switch (written.form) {
    case Form::Linear: return "gain";
    case Form::Poly:
    case Form::Foster: return "coefficient";
    case Form::Pwl:
    case Form::Freq: return "point";
    case Form::Laplace:
    case Form::Pole:
    case Form::Ztrans: return k < written.denominator ? "numerator" : "denominator";
    case Form::Transformer: return k == 0 ? "ratio" : "";
    default: return "";
    }
}

void controlled_values(const ElementLine& line, ElementValues& out) {
    const ControlledSource& written = line.controlled_source();
    out.controls = written.inputs;
    out.form = written.form;
    for (std::size_t k = 0; k < written.coeffs.size(); ++k) {
        const string_view name = number_name(written, k);
        if (!name.empty()) add(out, name, *line.file, written.coeffs[k]);
    }
    add_keys(line, written.params, out);
}

void mutual_values(const ElementLine& line, CardFinder& cards, const InstancePath& path,
                   ElementValues& out) {
    const MutualInductor& written = line.mutual_inductor();
    out.controls = written.inductors;
    // One inductor, or more than two, have a core. Between two inductors a word is the core
    // when there is such a card, also with a parameter of its name (deck `k_core_param`).
    const bool can_be_core = written.word.is_expr() && !written.word.quoted();
    const string_view word = line.text(written.word.text());
    if (can_be_core && (written.inductors.size() != 2 ||
                        cards.line_card(path, line, word).status == LineCard::Status::Found)) {
        out.model = word;
    } else {
        add(out, "k", *line.file, written.key.is_set() ? written.key : written.word);
    }
    add_keys(line, written.params, out);
}

void clear(ElementValues& out) {
    out.values.clear();
    out.model = string_view();
    out.function = Span::none();
    out.rcl = RclReading{};
    out.function_text = Span::none();
    out.form = ControlledSourceDevice::Form::Linear;
    out.controls.clear();
}

// Whether `.option scale` counts for a line with the card `card`
bool has_scaled_sizes(RecordKind kind, const Item<Model>* card) {
    if (kind == RecordKind::Mosfet) return true;
    if (card == nullptr) return false;
    if (kind == RecordKind::Resistor || kind == RecordKind::Capacitor) return true;
    const Value* level = kind == RecordKind::Diode ? card_level(*card) : nullptr;
    return level != nullptr && level->is_number() && level->as_number() == 3;
}

bool is_length(string_view name) {
    // `sa1`, `sb1`, `sw1`, `sa2`, ...
    const string_view word = name.substr(0, name.find_last_not_of("0123456789") + 1);
    if (word.size() < name.size()) return is_one_of(word, {"sa", "sb", "sw"});
    return is_one_of(name, {"l", "w", "pd", "ps", "pj", "sa", "sb", "sd", "sc", "lm", "wm", "lp",
                            "wp"});
}

} // namespace

void mosfet_values(const MosLine& mos, bool wl, ElementValues& out) {
    static constexpr string_view kPlaces[] = {"l", "w", "ad", "as", "pd", "ps", "nrd", "nrs"};
    const ElementLine& line = mos.line();
    clear(out);
    out.model = mos.model_name();
    std::size_t places = std::min<std::size_t>(mos.places(), 8);
    for (std::size_t k = 0; k < places; ++k) {
        ValueRef value;
        if (!mos.value_at(k, value)) continue;
        // `.option wl`: W first, then L.
        string_view name = wl && k < 2 ? kPlaces[1 - k] : kPlaces[k];
        out.values.push_back(ElementValue{name, value, mos.place_text(k), Form::Place});
    }
    add_keys(line, line.mosfet().params, out);
}

void element_values(const ElementLine& line, const InstancePath& path, CardFinder& cards,
                    const Selector& selector, ElementValues& out) {
    if (line.kind() == RecordKind::Mosfet) {
        mosfet_values(selector.read(line, path), selector.options().wl, out);
        return;
    }
    clear(out);
    switch (line.kind()) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor:
        rcl_values(line, cards, path, out);
        break;
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource:
    case RecordKind::Port:
        source_values(line, out);
        break;
    case RecordKind::Bjt:
    case RecordKind::Jfet:
    case RecordKind::Diode:
        model_element_values(line, out);
        break;
    case RecordKind::SubcktCall:
        add_keys(line, line.subckt_call().params, out);
        break;
    case RecordKind::ControlledSource:
        controlled_values(line, out);
        break;
    case RecordKind::MutualInductor:
        mutual_values(line, cards, path, out);
        break;
    default:
        out.model = line.text(line.multiport().model);
        add_keys(line, line.multiport().params, out);
        break;
    }
}

bool is_list_name(string_view name) {
    return is_one_of(name, {"poly", "reluctance", "transformer_nt", "hb", "hbac", "snac"});
}

bool can_be_word(const ElementLine& line, string_view name) {
    if (line.kind() == RecordKind::ControlledSource) return equals_ignore_case(name, "data");
    if (line.kind() != RecordKind::Multiport) return line.kind() == RecordKind::Port;
    const string_view element = line.name().substr(0, 1);
    if (is_one_of(element, {"t", "u"})) return false;
    return !equals_ignore_case(element, "w") || !is_one_of(name, {"l", "m"});
}

double scale_factor(double scale, RecordKind kind, const Item<Model>* card, string_view name) {
    if (scale == 1) return 1;
    if (kind == RecordKind::Jfet) return is_one_of(name, {"l", "w"}) ? scale : 1;
    if (!has_scaled_sizes(kind, card)) return 1;
    if (is_length(name)) return scale;
    return is_one_of(name, {"ad", "as", "area"}) ? scale * scale : 1;
}

} // namespace spice
