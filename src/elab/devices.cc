// The device that each kind of element line makes: its nodes, its values
// computed at the level being read, and its model.
#include <string>

#include "elab/elaborator.h"
#include "models/mos_line.h"
#include "text/chars.h"

namespace spice {

using std::string_view;

// Each line makes one device.
void Elaborator::element(const ElementLine& line) {
    if (!one_more_line()) return;
    Cell& cell = frames_.back().cell;
    switch (line.kind()) {
    case RecordKind::Resistor: passive(line, cell.resistors); break;
    case RecordKind::Capacitor: passive(line, cell.capacitors); break;
    case RecordKind::Inductor: passive(line, cell.inductors); break;
    case RecordKind::VoltageSource: source(line, cell.voltage_sources); break;
    case RecordKind::CurrentSource: source(line, cell.current_sources); break;
    case RecordKind::Mosfet: mosfet(line); break;
    case RecordKind::Bjt: bjt_or_diode(line, cell.bjts); break;
    case RecordKind::Diode: bjt_or_diode(line, cell.diodes); break;
    case RecordKind::ControlledSource: controlled_source(line); break;
    case RecordKind::MutualInductor: mutual_inductor(line); break;
    default: other(line); break;
    }
}

// The line and its nodes; its values are then in `values_`. (A MOSFET has its
// own reading: `mosfet`.)
void Elaborator::start(Device& device, const ElementLine& line) {
    device.line = &line;
    names_.clear();
    line_nodes(line, names_);
    device.nodes.reserve(names_.size());
    for (string_view name : names_) device.nodes.push_back(node(name));
    element_values(line, path(), finder_, selector(), values_);
}

void Elaborator::passive(const ElementLine& line, std::vector<PassiveDevice>& list) {
    PassiveDevice& device = list.emplace_back();
    start(device, line);
    if (!values_.model.empty()) device.model = model(line, values_.model);
    for (const ElementValue& value : values_.values) {
        const bool is_value = value.form == ElementValue::Form::Place &&
                              (value.name == "r" || value.name == "c" || value.name == "l");
        if (is_value) {
            device.has_value = compute(line, value.value, "value", device.value);
        } else {
            add_param(device, value);
        }
    }
    if (!values_.unread_value.is_set()) return;
    // A value before the model: HSPICE reads an R value as a third node and
    // rejects the line (golden `res_value_model`, `res_name_model`); it does
    // not read a C value and uses 0 (`cap_value_model`, `cap_name_model`).
    const std::string what = "`" + std::string(line.text(values_.unread_value)) +
                             "` is followed by the model name `" + std::string(values_.model) +
                             "`: HSPICE ";
    if (line.kind() == RecordKind::Resistor) {
        error(line, what + "reads it as a third node and rejects the deck");
    } else {
        device.has_value = true;
        warning(line, what + "does not read it and uses a capacitance of 0");
    }
}

void Elaborator::source(const ElementLine& line, std::vector<SourceDevice>& list) {
    SourceDevice& device = list.emplace_back();
    start(device, line);
    for (const ElementValue& value : values_.values) {
        if (value.form == ElementValue::Form::Key) {
            add_param(device, value);
        } else if (value.name == "dc") {
            (void)compute(line, value.value, "DC", device.dc);
        } else if (value.name == "ac") {
            device.has_ac = compute(line, value.value, "AC", device.ac_mag);
        } else if (value.name == "acphase") {
            (void)compute(line, value.value, "AC phase", device.ac_phase);
        }
    }
    if (values_.function.is_set()) {
        device.function = line.text(values_.function);
        device.function_args = line.text(values_.function_text);
    }
}

void Elaborator::mosfet(const ElementLine& line) {
    MosfetDevice& device = frames_.back().cell.mosfets.emplace_back();
    device.line = &line;
    // The selector's reading tells which words are nodes.
    const MosLine mos = selector().read(line, path());
    device.nodes.reserve(mos.nodes());
    for (std::size_t k = 0; k < mos.nodes(); ++k) device.nodes.push_back(node(mos.node(k)));

    Selection selection;
    SelectError why;
    const bool selected = selector().select(mos, path(), selection, why);
    if (selected) {
        device.l = selection.l;
        device.w = selection.w;
        device.nf = selection.nf;
        device.model = card_id(line, *selection.model, selection.level);
    } else {
        error(line, why.message());
    }
    mosfet_values(mos, selector().options().wl, values_);
    device.params.reserve(values_.values.size());
    for (const ElementValue& value : values_.values) {
        // L and W by place are the size of the selection, whose error is
        // already that of a size that cannot be computed.
        const bool is_size = value.form == ElementValue::Form::Place &&
                             (value.name == "l" || value.name == "w");
        const bool failed = !selected && why.kind == SelectError::Kind::Eval &&
                            equals_ignore_case(value.name, why.name);
        if (!is_size && !failed) add_param(device, value);
    }
}

void Elaborator::bjt_or_diode(const ElementLine& line, std::vector<Device>& list) {
    Device& device = list.emplace_back();
    start(device, line);
    device.model = model(line, values_.model);
    for (const ElementValue& value : values_.values) add_param(device, value);
}

// An E, F, G or H line. `bind_names` finds the voltage sources of an F or H
// line.
void Elaborator::controlled_source(const ElementLine& line) {
    using Form = ControlledSourceDevice::Form;
    ControlledSourceDevice& device = frames_.back().cell.controlled_sources.emplace_back();
    start(device, line);
    device.kind = line.controlled_source().kind;
    device.form = values_.form;
    // A number that cannot be computed is 0, with an error, so that the
    // others keep their places. The parameters of an expression read
    // voltages: they are not numbers.
    const char* what = device.form == Form::Pwl    ? "a point"
                       : device.form == Form::Poly ? "a coefficient"
                                                   : "the gain";
    for (const ElementValue& value : values_.values) {
        if (value.form != ElementValue::Form::Key) {
            double number = 0;
            (void)compute(line, value.value, what, number);
            device.values.push_back(number);
        } else if (device.form != Form::Behavioral) {
            add_param(device, value);
        }
    }
}

// A K line. `bind_names` finds its inductors.
void Elaborator::mutual_inductor(const ElementLine& line) {
    MutualInductorDevice& device = frames_.back().cell.mutual_inductors.emplace_back();
    start(device, line);
    for (const ElementValue& value : values_.values) {
        if (value.form == ElementValue::Form::Key) {
            add_param(device, value);
        } else {
            (void)compute(line, value.value, "K", device.coupling);
        }
    }
}

void Elaborator::other(const ElementLine& line) {
    frames_.back().cell.other_devices.emplace_back().line = &line;
    warning(line, "an element of this letter is kept as written: it joins no node");
}

} // namespace spice
