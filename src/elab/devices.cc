// The device that each kind of element line makes: its nodes, its values
// computed at the level being read, and its model.
#include <algorithm>
#include <string>

#include "elab/elaborator.h"
#include "models/mos_line.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

template <class List>
std::uint32_t next_place(const List& list) {
    return static_cast<std::uint32_t>(list.size());
}

} // namespace

// Each line makes one device.
void Elaborator::element(const ElementLine& line) {
    if (devices_ >= options_.max_devices) {
        add_problem(true, "",
                    "the circuit has more than " + std::to_string(options_.max_devices) +
                        " devices: the elaboration stops here");
        stop();
        return;
    }
    ++devices_;
    Frame& frame = frames_.back();
    switch (line.kind()) {
    case RecordKind::Resistor:
        circuit_.resistors.push_back(two_terminal<ResistorDevice>(line));
        break;
    case RecordKind::Capacitor:
        circuit_.capacitors.push_back(two_terminal<CapacitorDevice>(line));
        break;
    case RecordKind::Inductor:
        frame.inductors[ascii_lower(line.name())] = next_place(circuit_.inductors);
        circuit_.inductors.push_back(two_terminal<InductorDevice>(line));
        break;
    case RecordKind::VoltageSource:
        frame.voltage_sources[ascii_lower(line.name())] = next_place(circuit_.voltage_sources);
        circuit_.voltage_sources.push_back(source<VoltageSourceDevice>(line));
        break;
    case RecordKind::CurrentSource:
        circuit_.current_sources.push_back(source<CurrentSourceDevice>(line));
        break;
    case RecordKind::Mosfet:
        mosfet(line);
        break;
    case RecordKind::Bjt:
        bjt(line);
        break;
    case RecordKind::Diode:
        diode(line);
        break;
    case RecordKind::ControlledSource:
        controlled_source(line);
        break;
    case RecordKind::MutualInductor:
        mutual_inductor(line);
        break;
    default:
        other(line);
        break;
    }
}

// An R, C or L line.
template <class T>
T Elaborator::two_terminal(const ElementLine& line) {
    const Passive& written = line.passive();
    T device;
    device.n1 = node(line.text(written.n1));
    device.n2 = node(line.text(written.n2));
    read_values(line);
    if (!values_.model.empty()) device.model = model(line, values_.model);
    std::uint64_t first = circuit_.params.size();
    for (const ElementValue& value : values_.values) {
        bool is_value = value.form == ElementValue::Form::Place &&
                        (value.name == "r" || value.name == "c" || value.name == "l");
        if (is_value) {
            device.has_value = compute(line, value.value, "value", device.value);
        } else {
            add_param(line, value);
        }
    }
    // A value before the model: HSPICE reads an R value as a third node and
    // rejects the line (golden `res_value_model`, `res_name_model`); it does
    // not read a C value and uses 0 (`cap_value_model`, `cap_name_model`).
    if (values_.unread_value.is_set() && line.kind() == RecordKind::Resistor) {
        error(line, "`" + std::string(line.text(values_.unread_value)) +
                        "` is followed by the model name `" + std::string(values_.model) +
                        "`: HSPICE reads it as a third node and rejects the deck");
    } else if (values_.unread_value.is_set()) {
        device.has_value = true;
        device.value = 0.0;
        warning(line, "`" + std::string(line.text(values_.unread_value)) +
                          "` is followed by the model name `" + std::string(values_.model) +
                          "`: HSPICE does not read it and uses a capacitance of 0");
    }
    finish(device, line, first);
    return device;
}

// A V or I line.
template <class T>
T Elaborator::source(const ElementLine& line) {
    const Source& written = line.source();
    T device;
    device.n1 = node(line.text(written.n1));
    device.n2 = node(line.text(written.n2));
    read_values(line);
    std::uint64_t first = circuit_.params.size();
    for (const ElementValue& value : values_.values) {
        if (value.form == ElementValue::Form::Key) {
            add_param(line, value);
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
    finish(device, line, first);
    return device;
}

void Elaborator::mosfet(const ElementLine& line) {
    MosfetDevice device;
    // The selector's reading tells which words are nodes.
    MosLine mos = selector().read(line, path());
    device.node_count = static_cast<std::uint8_t>(std::min(mos.nodes(), device.nodes.size()));
    for (std::size_t k = 0; k < device.node_count; ++k) device.nodes[k] = node(mos.node(k));

    Selection selection;
    SelectError why;
    if (selector().select(mos, path(), selection, why)) {
        device.l = selection.l;
        device.w = selection.w;
        device.nf = selection.nf;
        device.model = card_id(line, *selection.model, selection.level);
    } else {
        error(line, why.message());
    }
    // L and W are the size of the selection.
    mosfet_values(mos, selector().options().wl, values_);
    std::uint64_t first = circuit_.params.size();
    for (const ElementValue& value : values_.values) {
        bool is_size = value.form == ElementValue::Form::Place &&
                       (value.name == "l" || value.name == "w");
        if (!is_size) add_param(line, value);
    }
    finish(device, line, first);
    circuit_.mosfets.push_back(device);
}

void Elaborator::bjt(const ElementLine& line) {
    const Bjt& written = line.bjt();
    BjtDevice device;
    device.collector = node(line.text(written.nc));
    device.base = node(line.text(written.nb));
    device.emitter = node(line.text(written.ne));
    if (written.ns.is_set()) device.substrate = node(line.text(written.ns));
    read_values(line);
    device.model = model(line, values_.model);
    std::uint64_t first = circuit_.params.size();
    for (const ElementValue& value : values_.values) add_param(line, value);
    finish(device, line, first);
    circuit_.bjts.push_back(device);
}

void Elaborator::diode(const ElementLine& line) {
    const Diode& written = line.diode();
    DiodeDevice device;
    device.anode = node(line.text(written.nplus));
    device.cathode = node(line.text(written.nminus));
    read_values(line);
    device.model = model(line, values_.model);
    std::uint64_t first = circuit_.params.size();
    for (const ElementValue& value : values_.values) add_param(line, value);
    finish(device, line, first);
    circuit_.diodes.push_back(device);
}

// An E, F, G or H line.
void Elaborator::controlled_source(const ElementLine& line) {
    using Form = ControlledSourceDevice::Form;
    const ControlledSource& written = line.controlled_source();
    ControlledSourceDevice device;
    device.kind = written.kind;
    device.n1 = node(line.text(written.n1));
    device.n2 = node(line.text(written.n2));
    read_values(line);
    device.form = values_.form;

    // The voltage sources of an F or H line are found when the level ends.
    bool by_current = written.kind == 'F' || written.kind == 'H';
    if (by_current) {
        device.inputs.first = circuit_.control_sources.size();
        device.inputs.count = static_cast<std::uint32_t>(values_.controls.size());
        circuit_.control_sources.resize(device.inputs.first + device.inputs.count, kNoId);
    } else {
        device.inputs.first = circuit_.control_nodes.size();
        device.inputs.count = static_cast<std::uint32_t>(values_.controls.size() / 2);
        for (Span name : values_.controls) circuit_.control_nodes.push_back(node(line.text(name)));
    }

    // A number that cannot be computed is 0, with an error, so that the
    // others keep their places. The parameters of an expression read
    // voltages: they are not numbers.
    const char* what = device.form == Form::Pwl    ? "a point"
                       : device.form == Form::Poly ? "a coefficient"
                                                   : "the gain";
    device.values.first = circuit_.values.size();
    std::uint64_t first = circuit_.params.size();
    for (const ElementValue& value : values_.values) {
        if (value.form != ElementValue::Form::Key) {
            double number = 0;
            (void)compute(line, value.value, what, number);
            circuit_.values.push_back(number);
        } else if (device.form != Form::Behavioral) {
            add_param(line, value);
        }
    }
    device.values.count = static_cast<std::uint32_t>(circuit_.values.size() - device.values.first);
    finish(device, line, first);
    if (by_current) frames_.back().by_current.push_back(next_place(circuit_.controlled_sources));
    circuit_.controlled_sources.push_back(device);
}

// A K line. Its inductors are found when the level ends.
void Elaborator::mutual_inductor(const ElementLine& line) {
    MutualInductorDevice device;
    read_values(line);
    std::uint64_t first = circuit_.params.size();
    for (const ElementValue& value : values_.values) {
        if (value.form == ElementValue::Form::Key) {
            add_param(line, value);
        } else {
            (void)compute(line, value.value, "K", device.coupling);
        }
    }
    finish(device, line, first);
    frames_.back().mutual.push_back(next_place(circuit_.mutual_inductors));
    circuit_.mutual_inductors.push_back(device);
}

void Elaborator::other(const ElementLine& line) {
    OtherDevice device;
    device.letter = line.other_element().letter;
    finish(device, line, circuit_.params.size());
    warning(line, "an element of this letter is kept as written: it joins no node");
    circuit_.other_devices.push_back(device);
}

} // namespace spice
