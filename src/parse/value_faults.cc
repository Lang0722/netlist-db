// The faults that HSPICE rejects inside the text of a value. Rules measured
// on HSPICE: golden/NOTES.md, "Comments, quotes and continuation lines".
#include "parse/value_faults.h"

#include "scan/lines.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;
using Fault = Value::Fault;

// Calls `f` with each value of the record `record` of `scope`
template <class F>
void for_each_value(Scope& scope, Record record, F f) {
    auto key_values = [&](std::vector<KeyValue>& list) {
        for (KeyValue& kv : list) f(kv.value);
    };
    auto text_values = [&](std::vector<TextValue>& list) {
        for (TextValue& v : list) f(v.value);
    };
    std::uint32_t i = record.index;
    switch (record.kind) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor: {
        Passive& e = record.kind == RecordKind::Resistor    ? scope.resistors[i]
                     : record.kind == RecordKind::Capacitor ? scope.capacitors[i]
                                                            : scope.inductors[i];
        f(e.value);
        text_values(e.positional);
        key_values(e.params);
        return;
    }
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource: {
        Source& e = record.kind == RecordKind::VoltageSource ? scope.voltage_sources[i]
                                                             : scope.current_sources[i];
        f(e.dc.value);
        f(e.ac_mag.value);
        f(e.ac_phase.value);
        text_values(e.func_args);
        key_values(e.params);
        return;
    }
    case RecordKind::Mosfet:
        text_values(scope.mosfets[i].positional);
        key_values(scope.mosfets[i].params);
        return;
    case RecordKind::Bjt:
        text_values(scope.bjts[i].positional);
        key_values(scope.bjts[i].params);
        return;
    case RecordKind::Diode:
        text_values(scope.diodes[i].positional);
        key_values(scope.diodes[i].params);
        return;
    case RecordKind::SubcktCall: key_values(scope.subckt_calls[i].params); return;
    case RecordKind::ControlledSource: {
        ControlledSource& e = scope.controlled_sources[i];
        if (e.pwl) {
            for (auto& point : e.pwl->points) {
                f(point.first);
                f(point.second);
            }
        }
        for (Value& coeff : e.coeffs) f(coeff);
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
        for (Value& value : scope.data[i].expressions) f(value);
        return;
    case RecordKind::InitialCondition: f(scope.initial_conditions[i].value); return;
    case RecordKind::Nodeset: f(scope.nodesets[i].value); return;
    case RecordKind::Command:
        for (Token& token : scope.commands[i].tokens) f(token.value);
        for (Value& value : scope.commands[i].values) f(value);
        return;
    case RecordKind::Subckt: key_values(scope.subckts[i].params); return;
    case RecordKind::Global:
    case RecordKind::Connect:
    case RecordKind::ProtectedRegion:
    case RecordKind::IgnoredEnd:
    case RecordKind::Include:
    case RecordKind::CondLine:
    case RecordKind::Alter:
        return;
    }
}

} // namespace

Value::Fault value_fault(string_view text, bool quoted) {
    if (text.find_first_of("\n${}") == kNotFound) return Fault::None;
    bool braces = false;
    bool dollar = false;
    // The quote that is open, or 0. A quoted text is inside its quotes to
    // its end.
    char quote = quoted ? '\'' : '\0';
    std::size_t depth = 0; // the open parentheses outside quotes
    for (bool first = true; !text.empty(); first = false) {
        string_view line = take_line(text);
        if (!first && !starts_with(trim_start(line), '+')) {
            // A line inside quotes that is not a `+` line (golden
            // `quoted_cmtline`, `quoted_blank_line`), and a `*` comment line
            // inside open parentheses (golden `paren_cmtline_call`). Else a
            // comment or blank line is passed over.
            if (quote != '\0') return Fault::LineInQuotes;
            if (depth > 0 && starts_with(trim_start(line), '*')) return Fault::CommentInParens;
            continue;
        }
        for (char c : line) {
            braces = braces || c == '{' || c == '}';
            if (quote != '\0') {
                dollar = dollar || c == '$';
                if (c == quote && !quoted) quote = '\0';
            } else if (c == '\'' || c == '"') {
                quote = c;
            } else if (c == '(') {
                ++depth;
            } else if (c == ')') {
                if (depth > 0) --depth;
            } else if (c == '$') {
                break; // a comment
            }
        }
    }
    if (braces) return Fault::Braces;
    return dollar ? Fault::DollarInQuotes : Fault::None;
}

void mark_value_faults(string_view file_text, Scope& scope, std::size_t first) {
    for (std::size_t k = first; k < scope.order.size(); ++k) {
        for_each_value(scope, scope.order[k], [&](Value& value) {
            if (value.is_expr()) {
                value.set_fault(value_fault(text_of(file_text, value.text()), value.quoted()));
            }
        });
    }
}

} // namespace spice
