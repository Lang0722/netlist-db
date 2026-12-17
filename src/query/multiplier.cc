// The check of a multiplier of zero or less on an element or `X` line.
#include "query/multiplier.h"

#include <vector>

#include "scan/number.h"
#include "text/chars.h"

namespace spice::query {

namespace {

const std::vector<KeyValue>* params_of(const ElementLine& line) {
    switch (line.kind()) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor: return &line.passive().params;
    case RecordKind::Mosfet: return &line.mosfet().params;
    case RecordKind::Bjt: return &line.bjt().params;
    case RecordKind::Diode: return &line.diode().params;
    case RecordKind::SubcktCall: return &line.subckt_call().params;
    case RecordKind::ControlledSource: return &line.controlled_source().params;
    case RecordKind::MutualInductor: return &line.mutual_inductor().params;
    default: return nullptr;
    }
}

// A sign, then one number and its scale
bool signed_number(std::string_view text, double& value) {
    text = trim_end(trim_start(text));
    double sign = 1;
    if (!text.empty() && (text[0] == '-' || text[0] == '+')) {
        if (text[0] == '-') sign = -1;
        text.remove_prefix(1);
    }
    ScannedNumber number;
    if (!scan_number(text, number) || number.len != text.size()) return false;
    value = sign * number.value;
    return true;
}

} // namespace

bool m_not_positive(const ElementLine& line, std::string& written) {
    const std::vector<KeyValue>* params = params_of(line);
    if (params == nullptr) return false;
    for (const KeyValue& kv : *params) {
        if (!equals_ignore_case(line.text(kv.key), "m")) continue;
        if (!kv.value.is_set()) return false;
        const std::string_view text = line.text(kv.value.text());
        double value = kv.value.is_number() ? kv.value.as_number() : 0;
        if (!kv.value.is_number() && !signed_number(text, value)) return false;
        if (!(value <= 0)) return false;
        written = std::string(text);
        return true;
    }
    return false;
}

const KeyValue* m_expression(const ElementLine& line) {
    if (line.kind() != RecordKind::SubcktCall) return nullptr;
    const KeyValue* last = nullptr;
    for (const KeyValue& kv : line.subckt_call().params) {
        if (equals_ignore_case(line.text(kv.key), "m")) last = &kv;
    }
    double value = 0;
    if (last == nullptr || !last->value.is_expr() ||
        signed_number(line.text(last->value.text()), value)) {
        return nullptr;
    }
    return last;
}

} // namespace spice::query
