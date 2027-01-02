#include "query/device_row.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "elab/circuit_names.h"
#include "elab/element_values.h"
#include "hier/instance.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

void set(DeviceRow& row, DeviceValue value) { set_value(row.params, std::move(value)); }

void set(DeviceRow& row, string_view name, double number) {
    // (`C1 a b infinity`: JSON has no such number)
    const bool is_infinity = std::isinf(number);
    set(row,
        DeviceValue{ascii_lower(name), !is_infinity, number, is_infinity ? "infinity" : "", {}});
}

// What a device of the type has more than its parameters
void add_values(const Circuit&, const Instance&, const Device&, DeviceRow&) {}
void add_values(const Circuit&, const Instance&, const PassiveDevice& d, DeviceRow& row) {
    if (d.has_value) set(row, d.name().substr(0, 1), d.value); // `r`, `c`, `l`
}
void add_values(const Circuit&, const Instance&, const SourceDevice& d, DeviceRow& row) {
    set(row, "dc", d.dc);
    if (d.has_ac) {
        set(row, "ac", d.ac_mag);
        set(row, "acphase", d.ac_phase);
    }
    row.function = ascii_lower(d.function);
    row.values = d.function_values;
}
void add_values(const Circuit&, const Instance&, const MosfetDevice& d, DeviceRow& row) {
    if (d.l > 0) set(row, "l", d.l); // (0: it cannot be computed)
    if (d.w > 0) set(row, "w", d.w);
    set(row, "nf", d.nf);
}
void add_values(const Circuit&, const Instance& at, const ControlledSourceDevice& d,
                DeviceRow& row) {
    row.form = form_name(d.form);
    row.values = d.values;
    row.denominator = d.denominator;
    for (std::uint32_t source : d.sources) {
        row.controls.push_back(
            source == kNoId ? string()
                            : ascii_lower(at.full_name(at.cell->voltage_sources[source].name())));
    }
}
void add_values(const Circuit& circuit, const Instance& at, const MutualInductorDevice& d,
                DeviceRow& row) {
    if (d.model == kNoId) set(row, "k", d.coupling);
    for (FlatInductor place : d.inductors) {
        row.controls.push_back(place == kNoInductor
                                   ? string()
                                   : ascii_lower(circuit.inductor_name(at.first_inductor + place)));
    }
}

template <class T>
DeviceRow row_of(const Circuit& circuit, const Instance& at, const T& d) {
    DeviceRow row;
    row.path = ascii_lower(at.full_name(d.name()));
    row.kind = kind_name(d.line->kind(), d.name());
    for (NodeId node : d.nodes) {
        row.nodes.push_back(ascii_lower(circuit.node_name(circuit.node(at, node))));
    }
    if (d.model != kNoId) {
        const spice::ModelCard& model = circuit.models[d.model];
        row.model = string(model.name);
        if (model.card != nullptr) {
            row.model_type = ascii_lower(model.card->text((*model.card)->type_text));
        }
    }
    row.m = at.m * d.m;
    add_values(circuit, at, d, row);
    for (const Param& p : d.params) {
        if (is_list_name(p.name)) {
            add_to_list(row.params, p.name, p.value);
        } else if (!is_multiplier(p.name)) {
            set(row, p.name, p.value);
        }
    }
    for (const Expression& e : d.expressions) {
        set(row, DeviceValue{ascii_lower(e.name), false, 0, e.text, {}});
    }
    return row;
}

} // namespace

void set_value(std::vector<DeviceValue>& values, DeviceValue value) {
    for (DeviceValue& known : values) {
        if (known.name != value.name) continue;
        known = std::move(value);
        return;
    }
    values.push_back(std::move(value));
}

void add_to_list(std::vector<DeviceValue>& values, string_view name, double number) {
    for (DeviceValue& known : values) {
        if (known.list.empty() || !equals_ignore_case(known.name, name)) continue;
        known.list.push_back(number);
        return;
    }
    values.push_back(DeviceValue{ascii_lower(name), true, number, string(), {number}});
}

DeviceRow device_row(const Circuit& circuit, const Instance& at, std::size_t number) {
    DeviceRow row;
    with_device(*at.cell, number,
                [&](const auto& device) { row = row_of(circuit, at, device); });
    return row;
}

std::vector<string> value_caveats(const Circuit& circuit) {
    if (circuit.errors + circuit.warnings == 0) return {};
    string counts;
    if (circuit.errors > 0) counts = counted(circuit.errors, "error", "errors");
    if (circuit.warnings > 0) {
        counts += (counts.empty() ? "" : " and ") +
                  counted(circuit.warnings, "warning", "warnings");
    }
    return {"the circuit has " + counts +
            " (query `diagnostics`): a value that cannot be computed is not in `params`"};
}

} // namespace spice::query
