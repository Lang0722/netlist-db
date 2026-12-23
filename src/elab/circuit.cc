// The flat circuit that the cells of a Circuit stand for.
#include "spice/circuit.h"

#include <algorithm>
#include <iterator>
#include <tuple>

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

std::string Instance::full_name(std::string_view name) const {
    std::string full = path;
    if (!full.empty()) full.push_back('.');
    return full.append(name);
}

Count Circuit::instance_count() const {
    Count n = 0;
    for (const Cell& cell : cells) n = add_counts(n, cell.copies);
    return n;
}

FlatNode Circuit::node_count() const {
    return add_counts(shared_nodes.size(), cells.back().all_nodes);
}

Count Circuit::device_count() const {
    Count n = 0;
    for (const Cell& cell : cells) {
        std::size_t devices = 0;
        for_each_list(cell, [&](const auto& list) { devices += list.size(); });
        n = add_counts(n, multiply_counts(cell.copies, devices));
    }
    return n;
}

Instance Circuit::root() const {
    Instance root;
    root.cell = &cells.back();
    root.first_node = shared_nodes.size();
    return root;
}

Instance Circuit::child(const Instance& above, const Call& call) const {
    Instance child;
    child.cell = &cells[call.cell];
    child.path = above.full_name(call.name());
    child.m = above.m * call.m;
    child.first_node = above.first_node + call.first_node;
    child.ports.reserve(call.nodes.size());
    for (NodeId at_port : call.nodes) child.ports.push_back(node(above, at_port));
    return child;
}

namespace {

void visit(const Circuit& circuit, const Instance& at,
           const std::function<void(const Instance&)>& f) {
    f(at);
    for (const Call& call : at.cell->calls) visit(circuit, circuit.child(at, call), f);
}

// A name can hold a `.`, so a path can have more than one reading: the first
// that is an instance counts.
bool find(const Circuit& circuit, const Instance& at, std::string_view path, Instance& found) {
    for (const Call& call : at.cell->calls) {
        const std::size_t size = call.name().size();
        if (!equals_ignore_case(path.substr(0, size), call.name())) continue;
        if (path.size() == size) {
            found = circuit.child(at, call);
            return true;
        }
        if (path[size] != '.') continue;
        if (find(circuit, circuit.child(at, call), path.substr(size + 1), found)) return true;
    }
    return false;
}

} // namespace

void Circuit::for_each_instance(const std::function<void(const Instance&)>& f) const {
    visit(*this, root(), f);
}

bool Circuit::find_instance(std::string_view path, Instance& found) const {
    if (path.empty()) {
        found = root();
        return true;
    }
    return find(*this, root(), path, found);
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
    std::string name;
    const Cell* cell = &cells.back();
    while (node >= cell->nodes.size()) {
        // The instance that holds it: the last one whose nodes start at `node`
        // or before
        const auto after = std::upper_bound(
            cell->calls.begin(), cell->calls.end(), node,
            [](FlatNode wanted, const Call& call) { return wanted < call.first_node; });
        const Call& call = *std::prev(after);
        name.append(call.name()).push_back('.');
        node -= call.first_node;
        cell = &cells[call.cell];
    }
    return name.append(cell->nodes[node]);
}

std::vector<std::pair<FlatNode, const StartVoltage*>> Circuit::start_voltages() const {
    // The cells that have one, or an instance with one: most circuits have few
    std::vector<bool> has_one(cells.size());
    for (std::size_t id = 0; id < cells.size(); ++id) {
        const std::vector<Call>& calls = cells[id].calls;
        has_one[id] = !cells[id].start_voltages.empty() ||
                      std::any_of(calls.begin(), calls.end(),
                                  [&](const Call& call) { return has_one[call.cell]; });
    }
    struct Given {
        FlatNode node;
        std::size_t depth; // of the instance
        const StartVoltage* voltage;
    };
    std::vector<Given> all;
    const std::function<void(const Instance&, std::size_t)> visit = [&](const Instance& at,
                                                                        std::size_t depth) {
        for (const StartVoltage& given : at.cell->start_voltages) {
            all.push_back(Given{node(at, given.node), depth, &given});
        }
        for (const Call& call : at.cell->calls) {
            if (has_one[call.cell]) visit(child(at, call), depth + 1);
        }
    };
    visit(root(), 0);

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
