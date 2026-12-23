// The device that each kind of element line makes: its nodes, its values
// computed at the level being read, and its model.
#include <limits>
#include <string>

#include "elab/elaborator.h"
#include "elab/source_t0.h"
#include "hier/roots.h"
#include "models/mos_line.h"
#include "netlist/level_nets.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice {

using std::string_view;

namespace {

// `1 node`, `2 nodes`
std::string counted(std::size_t count, const char* what) {
    return std::to_string(count) + " " + what + (count == 1 ? "" : "s");
}

} // namespace

// Each line makes one device.
void Elaborator::element(const ElementLine& line) {
    if (!one_more_line(line)) return;
    Cell& cell = frames_.back().cell;
    switch (line.kind()) {
    case RecordKind::Resistor: passive(line, cell.resistors); break;
    case RecordKind::Capacitor: passive(line, cell.capacitors); break;
    case RecordKind::Inductor: passive(line, cell.inductors); break;
    case RecordKind::VoltageSource: source(line, cell.voltage_sources); break;
    case RecordKind::CurrentSource: source(line, cell.current_sources); break;
    case RecordKind::Port: source(line, cell.port_elements); break;
    case RecordKind::Mosfet: mosfet(line); break;
    case RecordKind::Bjt: model_element(line, cell.bjts); break;
    case RecordKind::Jfet: model_element(line, cell.jfets); break;
    case RecordKind::Diode: model_element(line, cell.diodes); break;
    case RecordKind::ControlledSource: controlled_source(line); break;
    case RecordKind::MutualInductor: mutual_inductor(line); break;
    default: multiport(line); break;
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
            device.has_value = compute(device, value, device.value);
        } else {
            add_param(device, value);
        }
    }
    if (!values_.rcl.model_after_value) return;
    // A value before the model: HSPICE reads an R value as a third node and
    // rejects the line (decks `res_value_model`, `res_name_model`); it does not
    // read a C value and uses 0 (`cap_value_model`, `cap_name_model`).
    const std::string what = ticked(line.text(values_.rcl.value.text())) +
                             " is followed by the model name " + ticked(values_.model) +
                             ": HSPICE ";
    if (line.kind() == RecordKind::Resistor) {
        error(Kind::ValueThenModel, line, what + "reads it as a third node and rejects the deck");
    } else {
        device.has_value = true;
        warning(Kind::ValueThenModel, line,
                what + "does not read it and uses a capacitance of 0");
    }
}

void Elaborator::source(const ElementLine& line, std::vector<SourceDevice>& list) {
    SourceDevice& device = list.emplace_back();
    start(device, line);
    if (values_.function.is_set()) device.function = line.text(values_.function);
    // The pattern `b1011` of a `pat` is a word, the feedback `[5,2]` of an `lfsr` too.
    const bool has_words =
        equals_ignore_case(device.function, "pat") || equals_ignore_case(device.function, "lfsr");
    for (const ElementValue& value : values_.values) {
        if (value.form == ElementValue::Form::Argument) {
            // One that cannot be computed is 0, with an error, so that the
            // others keep their places.
            double number = 0;
            if (is_no_connection(line, device.function_values.size()) ||
                (has_words && !scope().eval(value.value).ok)) {
                number = std::numeric_limits<double>::quiet_NaN();
            } else {
                (void)compute(device, value, number);
            }
            device.function_values.push_back(number);
        } else if (equals_ignore_case(value.name, "pwlfile")) {
            warning(Kind::NotInCircuit, line,
                    "the points of a `pwl` are in the file `" +
                        std::string(line.text(value.text)) + "`, which is not read");
        } else if (value.form != ElementValue::Form::Place) {
            add_key(device, value);
        } else if (value.name == "dc") {
            device.has_dc = true;
            (void)compute(device, value, device.dc);
        } else if (value.name == "ac") {
            device.has_ac = compute(device, value, device.ac_mag);
        } else if (value.name == "acphase") {
            (void)compute(device, value, device.ac_phase);
        }
    }
    if (!device.has_dc && !device.function.empty()) dc_at_t0(device);
}

void Elaborator::dc_at_t0(SourceDevice& device) {
    const SourceT0 at_t0 = source_value_at_t0(*device.line, [&](ValueRef value) {
        return scope().eval(value, Origin::Kind::Element);
    });
    device.dc = at_t0.value;
    if (at_t0.status == SourceT0::Status::Value) return;
    if (at_t0.status == SourceT0::Status::Failed) return; // (the argument has its error)
    warning(Kind::NotInCircuit, *device.line,
            "the value of `" + std::string(device.function) +
                "` at time 0 is not known, so its DC value is 0 here");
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
    // (the size, when it is known, also without a model)
    device.l = selection.l;
    device.w = selection.w;
    device.nf = selection.nf;
    if (selected) {
        device.model = card_id(line, *selection.model, selection.level);
    } else {
        device.model = no_card(line, mos.model_name());
        selection_error(line, why);
        // A size that fails comes before the choice of the model, which can have no card
        if (why.kind != SelectError::Kind::NoModel &&
            !Selector::names_model(path(), ascii_lower(mos.model_name()))) {
            SelectError none;
            none.name = mos.model_name();
            selection_error(line, none);
        }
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

void Elaborator::selection_error(const ElementLine& line, const SelectError& why) {
    switch (why.kind) {
    case SelectError::Kind::NoModel: error(Kind::MissingModel, line, why.message()); break;
    case SelectError::Kind::Eval: value_error(line, why.name, why.error); break;
    case SelectError::Kind::NoBin: error(Kind::NoBin, line, why.message()); break;
    case SelectError::Kind::MissingLimits: error(Kind::BinLimits, line, why.message()); break;
    case SelectError::Kind::TooManyNodes:
    case SelectError::Kind::DigitFifthWord: error(Kind::NodeCount, line, why.message()); break;
    default:
        // (`check_multipliers` reports an `m` of zero or less, of any line)
        if (why.name != "M") error(Kind::BadValue, line, why.message());
        break;
    }
}

void Elaborator::model_element(const ElementLine& line, std::vector<Device>& list) {
    Device& device = list.emplace_back();
    start(device, line);
    device.model = model(line, values_.model);
    for (const ElementValue& value : values_.values) add_param(device, value);
}

// An E, F, G or H line. `bind_sources` finds the voltage sources of an F or H
// line.
void Elaborator::controlled_source(const ElementLine& line) {
    ControlledSourceDevice& device = frames_.back().cell.controlled_sources.emplace_back();
    start(device, line);
    device.kind = line.controlled_source().kind;
    device.form = values_.form;
    // A number that cannot be computed is 0, with an error, so that the
    // others keep their places.
    for (const ElementValue& value : values_.values) {
        if (value.form != ElementValue::Form::Key) {
            double number = 0;
            (void)compute(device, value, number);
            device.values.push_back(number);
        } else {
            add_key(device, value);
        }
    }
    if (device.form == ControlledSource::Form::Poly && device.values.size() == 1) {
        device.values.insert(device.values.begin(), 0.0);
    }
    device.denominator = line.controlled_source().denominator;
}

// A K line. `bind_inductors` finds its inductors.
void Elaborator::mutual_inductor(const ElementLine& line) {
    MutualInductorDevice& device = frames_.back().cell.mutual_inductors.emplace_back();
    start(device, line);
    if (!values_.model.empty()) device.model = model(line, values_.model);
    for (const ElementValue& value : values_.values) {
        if (value.form == ElementValue::Form::Key) {
            add_param(device, value);
        } else {
            (void)compute(device, value, device.coupling);
        }
    }
}

void Elaborator::multiport(const ElementLine& line) {
    Device& device = frames_.back().cell.multiports.emplace_back();
    start(device, line);
    if (!values_.model.empty()) device.model = model(line, values_.model);
    for (const ElementValue& value : values_.values) add_key(device, value);
    const bool is_u = ascii_lower(line.name().front()) == 'u';
    // (a line with an error can have no model)
    if (!is_u || device.model == kNoId || circuit_.models[device.model].card == nullptr) return;
    // The `nl` signal lines of the card, 1 without it, and the reference at each end
    const Param* nl = circuit_.models[device.model].param("nl");
    const double want = 2 * ((nl == nullptr ? 1 : nl->value) + 1);
    if (static_cast<double>(device.nodes.size()) == want) return;
    error(Kind::WrongModel, line,
          "it has " + counted(device.nodes.size(), "node") + ", and its model " +
              ticked(values_.model) + " has " + short_number(want) +
              " (`nl` lines and a reference, two times)");
}

// An X line that the walk cannot follow is a black box.
void Elaborator::not_followed(const ElementLine& line, const CallError& why) {
    BlackBox& device = frames_.back().cell.black_boxes.emplace_back();
    start(device, line);
    for (const ElementValue& value : values_.values) add_param_or_word(device, value);
    if (why.kind == CallError::Kind::NoSubckt) {
        device.model = undefined_callee(line);
        return;
    }
    device.def = find_subckt(path(), line.text(line.subckt_call().subckt));
    device.model = no_card(line, line.text(line.subckt_call().subckt));
    const std::string subckt = "subckt `" + qualified_name(*device.def) + "`";
    const char* no_instance = ", which HSPICE rejects: the line makes no instance";
    if (why.kind == CallError::Kind::NodeCount) {
        error(Kind::PortCount, line,
              "it has " + counted(why.nodes, "node") + ", but " + subckt + " has " +
                  counted(why.ports, "port") + no_instance);
    } else if (why.kind == CallError::Kind::Recursive) {
        error(Kind::Cycle, line,
              "it calls " + subckt + ", inside an instance of it" + no_instance);
    } else {
        error(Kind::TooDeep, line,
              "it calls " + subckt + " below " + std::to_string(kMaxHierarchyDepth) +
                  " levels of instances: the line makes no instance");
    }
}

// What an X line with no definition of its subckt calls. HSPICE rejects the
// deck when it can be nothing.
ModelId Elaborator::undefined_callee(const ElementLine& line) {
    const string_view name = line.text(line.subckt_call().subckt);
    const Callee callee = finder_.callee(netlist_, path(), line);
    const std::string missing = "no visible definition of subckt `" + std::string(name) + "`";
    const char* no_instance = ": the lines that call it make no instance";
    if (callee.kind == Callee::Kind::ModelType) {
        warning(Kind::MissingSubckt, line,
                "the model `" + std::string(name) + "` can be a Verilog-A module" + no_instance);
        return card_id(line, *callee.card, callee.level);
    }
    if (callee.kind == Callee::Kind::Hdl) {
        warning(Kind::MissingSubckt, line,
                missing + ", which can be a Verilog-A module (`.hdl` line)" + no_instance);
    } else {
        error(Kind::MissingSubckt, line, missing + no_instance);
    }
    return no_card(line, name);
}

} // namespace spice
