// The readers of the values of each kind of element line.
#include "elab/element_values.h"

#include <algorithm>
#include <functional>

#include "elab/rcl_line.h"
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

void add_keys(const ElementLine& line, const std::vector<KeyValue>& params, ElementValues& out) {
    for (const KeyValue& kv : params) add(out, line.text(kv.key), *line.file, kv.value, Form::Key);
}

// The last of each name (golden `elem_dup_kw`).
void add_last_keys(const ElementLine& line, const std::vector<KeyValue>& params,
                   ElementValues& out) {
    for (std::size_t k = 0; k < params.size(); ++k) {
        string_view key = line.text(params[k].key);
        bool again = std::any_of(params.begin() + static_cast<std::ptrdiff_t>(k) + 1,
                                 params.end(), [&](const KeyValue& later) {
                                     return equals_ignore_case(line.text(later.key), key);
                                 });
        if (!again) add(out, key, *line.file, params[k].value, Form::Key);
    }
}

void rcl_values(const ElementLine& line, CardFinder& cards, const InstancePath& path,
                ElementValues& out) {
    auto is_card = [&](string_view name) {
        return cards.line_card(path, line.kind(), name).status == LineCard::Status::Found;
    };
    // By reference: a std::function would keep a copy of the lambda on the heap.
    RclReading reading = read_rcl_line(line, std::ref(is_card));
    static constexpr string_view kValueNames[] = {"r", "c", "l"};
    static constexpr string_view kTcNames[] = {"tc1", "tc2"};
    std::size_t letter = line.kind() == RecordKind::Resistor   ? 0
                         : line.kind() == RecordKind::Capacitor ? 1
                                                                : 2;
    out.model = reading.model;
    if (reading.model_after_value) {
        out.unread_value = reading.value.text();
    } else if (reading.value.is_set()) {
        add(out, kValueNames[letter], *line.file, reading.value);
    }
    for (std::size_t k = 0; k < reading.tcs; ++k) {
        add(out, kTcNames[k], *line.file, reading.tc[k]);
    }
    add_last_keys(line, line.passive().params, out);
}

void source_values(const ElementLine& line, ElementValues& out) {
    const Source& written = line.source();
    auto place = [&](string_view name, const TextValue& text) {
        if (text.is_set()) add(out, name, *line.file, text.value);
    };
    place("dc", written.dc);
    place("ac", written.ac_mag);
    place("acphase", written.ac_phase);
    out.function = written.func_name;
    out.function_text = written.func_text;
    for (std::size_t k = 0; k < written.func_args.size(); ++k) {
        const Span text = written.func_args[k].text;
        if (k < written.func_values) {
            out.values.push_back(ElementValue{line.text(written.func_name),
                                              source_argument(line, k), text, Form::Argument});
        } else if (equals_ignore_case(line.text(text), "r")) {
            out.values.push_back(ElementValue{line.text(text), ValueRef::of_number(0), text,
                                              Form::ArgumentKey});
        }
    }
    for (const KeyValue& kv : written.func_params) {
        add(out, line.text(kv.key), *line.file, kv.value, Form::ArgumentKey);
    }
    add_keys(line, written.params, out);
}

// The places after the model name of a Q line, then of a D line.
void bjt_diode_values(const ElementLine& line, const std::vector<TextValue>& positional,
                      std::size_t places, const std::vector<KeyValue>& params,
                      ElementValues& out) {
    static constexpr string_view kPlaces[] = {"area", "pj"};
    for (std::size_t k = 0; k < std::min(places, positional.size()); ++k) {
        add(out, kPlaces[k], *line.file, positional[k].value);
    }
    add_keys(line, params, out);
}

void controlled_values(const ElementLine& line, ElementValues& out) {
    using DeviceForm = ControlledSourceDevice::Form;
    const ControlledSource& written = line.controlled_source();
    bool by_current = written.kind == 'F' || written.kind == 'H';
    if (by_current) {
        out.controls = written.ctrl_sources;
    } else {
        for (const auto& pair : written.ctrl_nodes) {
            out.controls.push_back(pair.first);
            out.controls.push_back(pair.second);
        }
    }
    if (written.pwl) {
        out.form = DeviceForm::Pwl;
        for (const auto& point : written.pwl->points) {
            add(out, "point", *line.file, point.first);
            add(out, "point", *line.file, point.second);
        }
    } else if (written.has_poly) {
        out.form = DeviceForm::Poly;
        for (const Value& coeff : written.coeffs) add(out, "coefficient", *line.file, coeff);
    } else if (out.controls.empty()) {
        out.form = DeviceForm::Behavioral;
    } else {
        out.form = DeviceForm::Linear;
        for (const Value& gain : written.coeffs) add(out, "gain", *line.file, gain);
    }
    add_keys(line, written.params, out);
}

void mutual_values(const ElementLine& line, ElementValues& out) {
    const MutualInductor& written = line.mutual_inductor();
    out.controls.push_back(written.l1);
    out.controls.push_back(written.l2);
    add(out, "k", *line.file, written.coupling);
    add_keys(line, written.params, out);
}

void clear(ElementValues& out) {
    out.values.clear();
    out.model = string_view();
    out.function = Span::none();
    out.unread_value = Span::none();
    out.function_text = Span::none();
    out.form = ControlledSourceDevice::Form::Linear;
    out.controls.clear();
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
        source_values(line, out);
        break;
    case RecordKind::Bjt:
        out.model = line.text(line.bjt().model);
        bjt_diode_values(line, line.bjt().positional, 1, line.bjt().params, out);
        break;
    case RecordKind::Diode:
        out.model = line.text(line.diode().model);
        bjt_diode_values(line, line.diode().positional, 2, line.diode().params, out);
        break;
    case RecordKind::SubcktCall:
        add_keys(line, line.subckt_call().params, out);
        break;
    case RecordKind::ControlledSource:
        controlled_values(line, out);
        break;
    case RecordKind::MutualInductor:
        mutual_values(line, out);
        break;
    default:
        add_keys(line, line.other_element().params, out);
        break;
    }
}

} // namespace spice
