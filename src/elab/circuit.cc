// The flat circuit that the cells of a Circuit stand for.
#include "spice/circuit.h"

#include <algorithm>
#include <iterator>
#include <tuple>

#include "elab/circuit_names.h"
#include "models/bin_rules.h"
#include "text/chars.h"

namespace spice {

const Param* ModelCard::param(std::string_view name) const {
    const Param* found = nullptr;
    for (const Param& p : params) {
        if (!equals_ignore_case(p.name, name)) continue;
        if (is_limit(name)) return &p;
        found = &p;
    }
    return found;
}

const Param* Device::param(std::string_view name) const {
    for (std::size_t k = params.size(); k-- > 0;) {
        if (equals_ignore_case(params[k].name, name)) return &params[k];
    }
    return nullptr;
}

const char* kind_name(ElabProblem::Kind kind) {
    using Kind = ElabProblem::Kind;
    switch (kind) {
    case Kind::ParserError: return "parser_error";
    case Kind::UndefinedParam: return "undefined_param";
    case Kind::UndefinedFunction: return "undefined_function";
    case Kind::Statistical: return "statistical_in_element";
    case Kind::StatisticalParam: return "statistical_in_param";
    case Kind::OverrideSelf: return "override_self";
    case Kind::BadValue: return "value_error";
    case Kind::Multiplier: return "m_not_positive";
    case Kind::MissingModel: return "unresolved_model";
    case Kind::WrongModel: return "wrong_model_type";
    case Kind::NoBin: return "no_bin";
    case Kind::BinLimits: return "bin_limits";
    case Kind::InductorLevel: return "inductor_model_level";
    case Kind::ValueThenModel: return "name_then_model";
    case Kind::NodeCount: return "node_count";
    case Kind::DuplicateName: return "duplicate_element";
    case Kind::FileTwice: return "file_included_twice";
    case Kind::DuplicateModel: return "duplicate_model";
    case Kind::DuplicateSubckt: return "duplicate_subckt";
    case Kind::DuplicateData: return "duplicate_data";
    case Kind::MissingDevice: return "unresolved_device";
    case Kind::MissingSubckt: return "unresolved_subckt";
    case Kind::PortCount: return "port_count_mismatch";
    case Kind::Cycle: return "subckt_cycle";
    case Kind::TooDeep: return "hierarchy_too_deep";
    case Kind::Condition: return "if_condition";
    case Kind::Connect: return "connect";
    case Kind::StartVoltage: return "start_voltage";
    case Kind::Analysis: return "analysis_values";
    case Kind::Output: return "output_values";
    case Kind::NotInCircuit: return "not_in_circuit";
    case Kind::TooLarge: return "circuit_too_large";
    }
    return "?";
}

std::string Instance::full_name(std::string_view name) const {
    std::string full = path;
    if (!full.empty()) full.push_back('.');
    return full.append(name);
}

const char* form_name(ControlledSourceDevice::Form form) {
    static constexpr const char* kNames[] = {
        "linear", "poly",   "pwl",   "behavioral", "laplace",     "pole",  "ztrans",
        "freq",   "foster", "delay", "opamp",      "transformer", "noise", "vmrf"};
    return kNames[static_cast<std::size_t>(form)];
}

const Call& Cell::call_with(std::uint64_t place, std::uint64_t Call::*first) const {
    // The last one that starts at `place` or before
    const auto starts_after = [&](std::uint64_t wanted, const Call& call) {
        return wanted < call.*first;
    };
    return *std::prev(std::upper_bound(calls.begin(), calls.end(), place, starts_after));
}

Count Circuit::instance_count() const {
    Count n = 0;
    for (const Cell& cell : cells) n = add_counts(n, cell.copies);
    return n;
}

FlatNode Circuit::node_count() const {
    return add_counts(shared_nodes.size(), cells[root_cell].all_nodes);
}

Count Circuit::device_count() const {
    Count n = 0;
    for (const Cell& cell : cells) {
        n = add_counts(n, multiply_counts(cell.copies, spice::device_count(cell)));
    }
    return n;
}

Instance Circuit::root() const {
    Instance root;
    root.cell = &cells[root_cell];
    root.first_node = shared_nodes.size();
    return root;
}

Instance Circuit::child(const Instance& above, const Call& call) const {
    Instance child;
    child.cell = &cells[call.cell];
    child.path = above.full_name(call.name());
    child.depth = above.depth + 1;
    child.m = above.m * call.m;
    child.first_node = above.first_node + call.first_node;
    child.first_inductor = above.first_inductor + call.first_inductor;
    child.ports.reserve(call.nodes.size());
    for (NodeId at_port : call.nodes) child.ports.push_back(node(above, at_port));
    return child;
}

namespace {

// Those of the cells `wanted`; `has_one` tells the cells with such an instance in them.
void visit(const Circuit& circuit, const Instance& at, const std::vector<bool>& wanted,
           const std::vector<bool>& has_one, const std::function<void(const Instance&)>& f) {
    if (wanted[static_cast<std::size_t>(at.cell - circuit.cells.data())]) f(at);
    for (const Call& call : at.cell->calls) {
        if (has_one[call.cell]) visit(circuit, circuit.child(at, call), wanted, has_one, f);
    }
}

// The cell of the instance that has the node or the inductor `place` of the circuit, `path` with
// a `.` at its end, and `place` in the `list` of the cell. An instance has its own ones, then
// those of each call, from `first`.
template <class T>
const Cell& holder(const Circuit& circuit, std::vector<T> Cell::*list, std::uint64_t Call::*first,
                   std::uint64_t& place, std::string& path) {
    const Cell* cell = &circuit.cells[circuit.root_cell];
    while (place >= (cell->*list).size()) {
        const Call& call = cell->call_with(place, first);
        path.append(call.name()).push_back('.');
        place -= call.*first;
        cell = &circuit.cells[call.cell];
    }
    return *cell;
}

} // namespace

void Circuit::for_each_instance(const std::function<void(const Instance&)>& f) const {
    for_each_instance(std::vector<bool>(cells.size(), true), f);
}

void Circuit::for_each_instance(const std::vector<bool>& wanted,
                                const std::function<void(const Instance&)>& f) const {
    std::vector<bool> has_one = wanted;
    for (std::size_t id = 0; id < cells.size(); ++id) {
        for (const Call& call : cells[id].calls) {
            if (has_one[call.cell]) has_one[id] = true;
        }
    }
    if (has_one[root_cell]) visit(*this, root(), wanted, has_one, f);
}

FlatNode Circuit::node(const Instance& instance, NodeId node) const {
    std::size_t place = node;
    if (place < shared_nodes.size()) return place;
    place -= shared_nodes.size();
    if (place < instance.ports.size()) return instance.ports[place];
    place -= instance.ports.size();
    const std::size_t own = instance.cell->nodes.size();
    return instance.first_node + (place < own ? place : instance.cell->inner_nodes[place - own]);
}

std::string Circuit::node_name(FlatNode node) const {
    if (node < shared_nodes.size()) return std::string(shared_nodes[node]);
    node -= shared_nodes.size();
    std::string path;
    const Cell& cell = holder(*this, &Cell::nodes, &Call::first_node, node, path);
    return path.append(cell.nodes[node]);
}

std::string Circuit::inductor_name(FlatInductor inductor) const {
    std::string path;
    const Cell& cell = holder(*this, &Cell::inductors, &Call::first_inductor, inductor, path);
    return path.append(cell.inductors[inductor].name());
}

std::vector<std::pair<FlatNode, const StartVoltage*>> Circuit::start_voltages() const {
    std::vector<bool> has_one; // most circuits have few
    for (const Cell& cell : cells) has_one.push_back(!cell.start_voltages.empty());
    struct Given {
        FlatNode node;
        std::size_t depth; // of the instance
        const StartVoltage* voltage;
    };
    std::vector<Given> all;
    for_each_instance(has_one, [&](const Instance& at) {
        for (const StartVoltage& given : at.cell->start_voltages) {
            all.push_back(Given{node(at, given.node), at.depth, &given});
        }
    });

    const auto key = [](const Given& given) {
        return std::make_tuple(given.node, given.voltage->is_held, given.depth);
    };
    std::stable_sort(all.begin(), all.end(),
                     [&](const Given& a, const Given& b) { return key(a) < key(b); });
    std::vector<std::pair<FlatNode, const StartVoltage*>> voltages;
    for (const Given& given : all) {
        if (voltages.empty() || voltages.back().first != given.node) {
            voltages.emplace_back(given.node, given.voltage);
        } else {
            voltages.back().second = given.voltage;
        }
    }
    return voltages;
}

} // namespace spice
