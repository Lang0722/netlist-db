// The faults that HSPICE rejects inside the text of a value (Value::Fault):
// found in the values of a statement once it is read, and kept on each value.
// The parser gives one diagnostic for the values of a statement.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "spice/tree.h"

namespace spice {

// The fault of the text of a value. `quoted`: all of `text` is inside quotes.
Value::Fault value_fault(std::string_view text, bool quoted);

// Calls `f` with each value of the record `record` of `scope` (a Scope or a
// const Scope)
template <class S, class F>
void for_each_value(S& scope, Record record, F f) {
    auto key_values = [&](auto& list) {
        for (auto& kv : list) f(kv.value);
    };
    auto values = [&](auto& list) {
        for (auto& value : list) f(value);
    };
    std::uint32_t i = record.index;
    switch (record.kind) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor: {
        auto& e = record.kind == RecordKind::Resistor    ? scope.resistors[i]
                  : record.kind == RecordKind::Capacitor ? scope.capacitors[i]
                                                         : scope.inductors[i];
        f(e.word);
        values(e.more_words);
        f(e.key);
        key_values(e.params);
        return;
    }
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource:
    case RecordKind::Port: {
        auto& e = record.kind == RecordKind::VoltageSource   ? scope.voltage_sources[i]
                  : record.kind == RecordKind::CurrentSource ? scope.current_sources[i]
                                                             : scope.port_elements[i];
        f(e.dc);
        f(e.ac_mag);
        f(e.ac_phase);
        values(e.func_args);
        key_values(e.func_params);
        key_values(e.params);
        return;
    }
    case RecordKind::Mosfet:
        values(scope.mosfets[i].positional);
        key_values(scope.mosfets[i].params);
        return;
    case RecordKind::Bjt:
        values(scope.bjts[i].positional);
        key_values(scope.bjts[i].params);
        return;
    case RecordKind::Jfet:
        values(scope.jfets[i].positional);
        key_values(scope.jfets[i].params);
        return;
    case RecordKind::Diode:
        values(scope.diodes[i].positional);
        key_values(scope.diodes[i].params);
        return;
    case RecordKind::SubcktCall: key_values(scope.subckt_calls[i].params); return;
    case RecordKind::ControlledSource: {
        auto& e = scope.controlled_sources[i];
        if (e.pwl) {
            for (auto& point : e.pwl->points) {
                f(point.first);
                f(point.second);
            }
        }
        for (auto& coeff : e.coeffs) f(coeff);
        key_values(e.params);
        return;
    }
    case RecordKind::MutualInductor:
        f(scope.mutual_inductors[i].coupling);
        key_values(scope.mutual_inductors[i].params);
        return;
    case RecordKind::OtherElement: key_values(scope.other_elements[i].params); return;
    case RecordKind::Param: f(scope.params[i].value); return;
    case RecordKind::ParamFunction: f(scope.param_functions[i].body); return;
    case RecordKind::Option: f(scope.options[i].value); return;
    case RecordKind::Model: key_values(scope.models[i].params); return;
    case RecordKind::Data:
        for (auto& value : scope.data[i].expressions) f(value);
        return;
    case RecordKind::InitialCondition: f(scope.initial_conditions[i].value); return;
    case RecordKind::Nodeset: f(scope.nodesets[i].value); return;
    case RecordKind::Analysis: {
        auto& analysis = scope.analyses[i];
        values(analysis.values);
        key_values(analysis.params);
        for (auto& sweep : analysis.sweeps) {
            values(sweep.values);
            key_values(sweep.params);
        }
        return;
    }
    case RecordKind::Output:
        for (auto& variable : scope.outputs[i].variables) f(variable.expression);
        return;
    case RecordKind::Measure:
        for (auto& part : scope.measures[i].parts) {
            for (auto& variable : part.variables) f(variable.expression);
            key_values(part.params);
        }
        return;
    case RecordKind::Subckt: key_values(scope.subckts[i].params); return;
    case RecordKind::Global:
    case RecordKind::Connect:
    case RecordKind::Command:
    case RecordKind::EncryptedBlock:
    case RecordKind::IgnoredEnd:
    case RecordKind::Include:
    case RecordKind::CondLine:
    case RecordKind::Alter: return;
    }
}

// After a line whose reading stopped at `stop`: Value::Fault::TextAfter for the
// value that ends there
void mark_cut_value(Scope& scope, Record record, std::size_t stop);

// Sets the fault of each value of `record` of `scope`, and gives the first value
// that has one (none: a value that is not set). Inline: it runs on every
// statement.
inline Value mark_value_faults(std::string_view file_text, Scope& scope, Record record) {
    Value first;
    for_each_value(scope, record, [&](Value& value) {
        if (!value.is_expr()) return;
        value.set_fault(value_fault(text_of(file_text, value.text()), value.quoted()));
        if (value.fault() != Value::Fault::None && !first.is_set()) first = value;
    });
    return first;
}

} // namespace spice
