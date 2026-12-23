// The check of a multiplier of zero or less on an element or `X` line.
#include "query/multiplier.h"

#include <vector>

#include "hier/instance.h"
#include "scan/number.h"
#include "text/chars.h"

namespace spice::query {

namespace {

const std::vector<KeyValue>* params_of(const ElementLine& line) {
    switch (line.kind()) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor: return &line.passive().params;
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource: return &line.source().params;
    case RecordKind::Mosfet: return &line.mosfet().params;
    case RecordKind::Bjt: return &line.bjt().params;
    case RecordKind::Diode: return &line.diode().params;
    case RecordKind::SubcktCall: return &line.subckt_call().params;
    case RecordKind::ControlledSource: return &line.controlled_source().params;
    case RecordKind::MutualInductor: return &line.mutual_inductor().params;
    case RecordKind::OtherElement: return &line.other_element().params;
    default: return nullptr;
    }
}

// The `m=` that counts: the last one of the line; null when it has none
const KeyValue* last_m(const ElementLine& line, const std::vector<KeyValue>& params) {
    const KeyValue* last = nullptr;
    for (const KeyValue& kv : params) {
        if (is_multiplier(line.text(kv.key))) last = &kv;
    }
    return last;
}

// One number and its scale, with an optional sign
bool one_number(std::string_view text, double& value) {
    text = trim(text);
    ScannedNumber number;
    if (!scan_number(text, number) || number.len != text.size()) return false;
    value = number.value;
    return true;
}

} // namespace

bool m_not_positive(const ElementLine& line, std::string& written) {
    const std::vector<KeyValue>* params = params_of(line);
    if (params == nullptr) return false;
    const KeyValue* m = last_m(line, *params);
    if (m == nullptr || !m->value.is_set()) return false;
    const std::string_view text = line.text(m->value.text());
    double value = m->value.is_number() ? m->value.as_number() : 0;
    if (!m->value.is_number() && !one_number(text, value)) return false;
    if (!(value <= 0)) return false;
    written = std::string(text);
    return true;
}

const KeyValue* m_expression(const ElementLine& line) {
    if (line.kind() != RecordKind::SubcktCall) return nullptr;
    const KeyValue* m = last_m(line, line.subckt_call().params);
    double value = 0;
    if (m == nullptr || !m->value.is_expr() || one_number(line.text(m->value.text()), value)) {
        return nullptr;
    }
    return m;
}

} // namespace spice::query
