// The device that each kind of element line makes.
//
// Each function reads one line of the level being read: it finds its
// nodes, computes its values with the parameters of that level, finds its
// model, and adds the device to its list of the Circuit.
#include <algorithm>
#include <string>

#include "elab/elaborator.h"
#include "elab/rcl_line.h"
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

void Elaborator::element(const ElementLine& line) {
    if (circuit_.device_count() >= options_.max_devices) {
        add_problem(true, "",
                    "the circuit has more than " + std::to_string(options_.max_devices) +
                        " devices: the elaboration stops here");
        stop();
        return;
    }
    Frame& frame = frames_.back();
    switch (line.kind()) {
    case RecordKind::Resistor:
        circuit_.resistors.push_back(two_terminal<ResistorDevice>(line, ModelType::R));
        break;
    case RecordKind::Capacitor:
        circuit_.capacitors.push_back(two_terminal<CapacitorDevice>(line, ModelType::C));
        break;
    case RecordKind::Inductor:
        frame.inductors[ascii_lower(line.name())] = next_place(circuit_.inductors);
        circuit_.inductors.push_back(two_terminal<InductorDevice>(line, ModelType::L));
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

// An R, C or L line
template <class T>
T Elaborator::two_terminal(const ElementLine& line, ModelType type) {
    const Passive& written = line.passive();
    T device;
    device.n1 = node(line.text(written.n1));
    device.n2 = node(line.text(written.n2));
    // (which word is the value and which the model: see rcl_line.h)
    RclReading reading =
        read_rcl_line(line, [&](string_view name) { return names_model(name, type); });
    if (!reading.model.empty()) device.model = model(line, reading.model, type, type);
    if (reading.has_value) device.has_value = compute(line, reading.value, "value", device.value);
    static const string_view kPlaces[] = {"tc1", "tc2"};
    for (std::size_t k = 0; k < reading.tcs; ++k) place(kPlaces[k], reading.tc[k]);
    finish(device, line, written.params);
    return device;
}

// A V or I line
template <class T>
T Elaborator::source(const ElementLine& line) {
    const Source& written = line.source();
    T device;
    device.n1 = node(line.text(written.n1));
    device.n2 = node(line.text(written.n2));
    auto value = [&](const TextValue& text, string_view what, double& out) {
        return text.is_set() && compute(line, value_ref(*line.file, text.value), what, out);
    };
    (void)value(written.dc, "DC", device.dc);
    device.has_ac = value(written.ac_mag, "AC", device.ac_mag);
    (void)value(written.ac_phase, "AC phase", device.ac_phase);
    if (written.func_name.is_set()) {
        device.function = line.text(written.func_name);
        device.function_args = line.text(written.func_args);
    }
    finish(device, line, written.params);
    return device;
}

void Elaborator::mosfet(const ElementLine& line) {
    MosfetDevice device;
    // (the reader of the selector tells which words are nodes)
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
    // The places after the model name: L and W (in `l` and `w` above),
    // then these.
    static const string_view kPlaces[] = {"ad", "as", "pd", "ps", "nrd", "nrs"};
    for (std::size_t k = 0; k < 6 && k + 2 < mos.places(); ++k) {
        ValueRef value;
        if (mos.value_at(k + 2, value)) place(kPlaces[k], value);
    }
    finish(device, line, line.mosfet().params);
    circuit_.mosfets.push_back(device);
}

void Elaborator::bjt(const ElementLine& line) {
    const Bjt& written = line.bjt();
    BjtDevice device;
    device.collector = node(line.text(written.nc));
    device.base = node(line.text(written.nb));
    device.emitter = node(line.text(written.ne));
    if (written.ns.is_set()) device.substrate = node(line.text(written.ns));
    device.model = model(line, line.text(written.model), ModelType::Npn, ModelType::Pnp);
    if (!written.positional.empty()) {
        place("area", value_ref(*line.file, written.positional[0].value));
    }
    finish(device, line, written.params);
    circuit_.bjts.push_back(device);
}

void Elaborator::diode(const ElementLine& line) {
    const Diode& written = line.diode();
    DiodeDevice device;
    device.anode = node(line.text(written.nplus));
    device.cathode = node(line.text(written.nminus));
    device.model = model(line, line.text(written.model), ModelType::D, ModelType::D);
    // (the parser reads at most two values after the model)
    static const string_view kPlaces[] = {"area", "pj"};
    std::size_t places = std::min<std::size_t>(written.positional.size(), 2);
    for (std::size_t k = 0; k < places; ++k) {
        place(kPlaces[k], value_ref(*line.file, written.positional[k].value));
    }
    finish(device, line, written.params);
    circuit_.diodes.push_back(device);
}

// An E, F, G or H line
void Elaborator::controlled_source(const ElementLine& line) {
    const ControlledSource& written = line.controlled_source();
    ControlledSourceDevice device;
    device.kind = written.kind;
    device.n1 = node(line.text(written.n1));
    device.n2 = node(line.text(written.n2));

    // What controls it. The voltage sources of an F or H line are found
    // when the level ends (see Frame::by_current).
    bool by_current = written.kind == 'F' || written.kind == 'H';
    if (by_current) {
        device.inputs.first = circuit_.control_sources.size();
        device.inputs.count = static_cast<std::uint32_t>(written.ctrl_sources.size());
        circuit_.control_sources.resize(device.inputs.first + device.inputs.count, kNoId);
    } else {
        device.inputs.first = circuit_.control_nodes.size();
        device.inputs.count = static_cast<std::uint32_t>(written.ctrl_nodes.size());
        for (const auto& pair : written.ctrl_nodes) {
            circuit_.control_nodes.push_back(node(line.text(pair.first)));
            circuit_.control_nodes.push_back(node(line.text(pair.second)));
        }
    }

    // Its numbers. One that cannot be computed is 0, with an error: the
    // others keep their places.
    device.values.first = circuit_.values.size();
    auto add_value = [&](const Value& value, string_view what) {
        double number = 0;
        (void)compute(line, value_ref(*line.file, value), what, number);
        circuit_.values.push_back(number);
    };
    if (written.pwl) {
        device.form = ControlledSourceDevice::Form::Pwl;
        for (const auto& point : written.pwl->points) {
            add_value(point.first, "a point");
            add_value(point.second, "a point");
        }
    } else if (written.has_poly) {
        device.form = ControlledSourceDevice::Form::Poly;
        for (const Value& coeff : written.coeffs) add_value(coeff, "a coefficient");
    } else if (device.inputs.count == 0) {
        device.form = ControlledSourceDevice::Form::Behavioral;
    } else {
        device.form = ControlledSourceDevice::Form::Linear;
        for (const Value& gain : written.coeffs) add_value(gain, "the gain");
    }
    device.values.count = static_cast<std::uint32_t>(circuit_.values.size() - device.values.first);

    // (the parameters of an expression read voltages: they are not numbers)
    static const std::vector<KeyValue> kNone;
    bool behavioral = device.form == ControlledSourceDevice::Form::Behavioral;
    finish(device, line, behavioral ? kNone : written.params);
    if (by_current) frames_.back().by_current.push_back(next_place(circuit_.controlled_sources));
    circuit_.controlled_sources.push_back(device);
}

// A K line. Its inductors are found when the level ends (see Frame::mutual).
void Elaborator::mutual_inductor(const ElementLine& line) {
    const MutualInductor& written = line.mutual_inductor();
    MutualInductorDevice device;
    (void)compute(line, value_ref(*line.file, written.coupling), "K", device.coupling);
    finish(device, line, written.params);
    frames_.back().mutual.push_back(next_place(circuit_.mutual_inductors));
    circuit_.mutual_inductors.push_back(device);
}

// A line of a letter with no reader
void Elaborator::other(const ElementLine& line) {
    OtherDevice device;
    device.letter = line.other_element().letter;
    static const std::vector<KeyValue> kNone;
    finish(device, line, kNone);
    warning(line, "an element of this letter is kept as written: it joins no node");
    circuit_.other_devices.push_back(device);
}

} // namespace spice
