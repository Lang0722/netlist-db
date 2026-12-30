#include "elab/cell_contents.h"

#include <string_view>
#include <vector>

#include "text/number_text.h"

namespace spice {

namespace {

using std::string_view;

void add(Digest& digest, const std::vector<NodeId>& nodes) {
    digest.add(nodes.size());
    for (NodeId node : nodes) digest.add(node);
}

void add(Digest& digest, const Device& device) {
    digest.add_pointer(device.line);
    digest.add(device.model);
    digest.add(bits_of(device.m));
    add(digest, device.nodes);
    digest.add(device.params.size());
    for (const Param& param : device.params) {
        // (the same text of the line, or the same name of a place)
        digest.add_pointer(param.name.data());
        digest.add(bits_of(param.value));
    }
    digest.add(device.expressions.size());
    for (const Expression& expression : device.expressions) {
        digest.add_pointer(expression.name.data());
        digest.add(expression.text);
    }
}

void add(Digest& digest, const std::vector<double>& values) {
    digest.add(values.size());
    for (double value : values) digest.add(bits_of(value));
}

const Device& base(const Device& device) { return device; }

void add(Digest& digest, const PassiveDevice& device) {
    add(digest, base(device));
    digest.add(device.has_value ? 1 : 0);
    digest.add(bits_of(device.value));
}

void add(Digest& digest, const BlackBox& device) {
    add(digest, base(device));
    digest.add_pointer(device.def);
}

void add(Digest& digest, const SourceDevice& device) {
    add(digest, base(device));
    digest.add(device.has_dc ? 1 : 0);
    digest.add(bits_of(device.dc));
    digest.add(device.has_ac ? 1 : 0);
    digest.add(bits_of(device.ac_mag));
    digest.add(bits_of(device.ac_phase));
    add(digest, device.function_values);
}

void add(Digest& digest, const MosfetDevice& device) {
    add(digest, base(device));
    digest.add(bits_of(device.l));
    digest.add(bits_of(device.w));
    digest.add(bits_of(device.nf));
}

void add(Digest& digest, const ControlledSourceDevice& device) {
    add(digest, base(device));
    add(digest, device.values);
}

void add(Digest& digest, const MutualInductorDevice& device) {
    add(digest, base(device));
    digest.add(bits_of(device.coupling));
}

} // namespace

Digest contents(const Cell& cell, const ProblemList::OfLevel& problems) {
    Digest digest;
    for (string_view name : cell.port_names) digest.add(name);
    digest.add(cell.nodes.size());
    for (string_view name : cell.nodes) digest.add(name);
    for (const Call& call : cell.calls) {
        // (the walk adds the line and the cell)
        digest.add(bits_of(call.m));
        add(digest, call.nodes);
    }
    for_each_list(cell, [&](const auto& list) {
        digest.add(list.size());
        for (const auto& device : list) add(digest, device);
    });
    digest.add(cell.start_voltages.size());
    for (const StartVoltage& given : cell.start_voltages) {
        digest.add_pointer(given.line);
        digest.add(given.node);
        digest.add(bits_of(given.value));
    }
    for (const ProblemList::OfLine& one : problems) {
        digest.add(one.problem);
        digest.add(one.place);
    }
    return digest;
}

} // namespace spice
