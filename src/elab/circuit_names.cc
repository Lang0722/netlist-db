#include "elab/circuit_names.h"

#include <algorithm>

namespace spice {

using std::size_t;
using std::string_view;

namespace {

// The names of the ports, then of the own nodes of `cell`, as a path gives them
auto node_names(const Cell& cell) {
    return [&cell](size_t k) -> string_view {
        if (k >= cell.ports) return cell.nodes[k - cell.ports];
        const string_view port = port_name_at(cell, k);
        return is_ground_name(port) ? "0" : port;
    };
}

auto device_names(const Cell& cell) {
    return [&cell](size_t k) { return device_at(cell, k).name(); };
}

} // namespace

size_t device_count(const Cell& cell) {
    size_t count = 0;
    for_each_list(cell, [&](const auto& list) { count += list.size(); });
    return count;
}

const Device& device_at(const Cell& cell, size_t number) {
    const Device* found = nullptr;
    with_device(cell, number, [&](const Device& device) { found = &device; });
    return *found; // NOLINT(clang-analyzer-core*): `number` is one of the cell
}

string_view port_name_at(const Cell& cell, size_t port) {
    return cell.port_names.empty() ? text_of(cell.def->file->text, cell.def->def->ports[port])
                                   : cell.port_names[port];
}

string_view node_name(const Circuit& circuit, const Cell& cell, NodeId node) {
    const size_t shared = circuit.shared_nodes.size();
    if (node < shared) return circuit.shared_nodes[node];
    const size_t place = node - shared;
    return place < cell.ports ? port_name_at(cell, place) : cell.nodes[place - cell.ports];
}

std::vector<PortNode> ports_of(const Circuit& circuit, CellId id) {
    const Cell& cell = circuit.cells[id];
    std::vector<PortNode> ports;
    for (size_t k = 0; k < cell.ports; ++k) {
        const auto node = static_cast<NodeId>(circuit.shared_nodes.size() + k);
        ports.push_back({port_name_at(cell, k), node});
    }
    if (id != circuit.root_cell || cell.def == nullptr) return ports;
    CircuitNames names(circuit);
    for (const Span port : cell.def->def->ports) {
        const string_view name = text_of(cell.def->file->text, port);
        ports.push_back({name, names.node_in(id, name)});
    }
    return ports;
}

// ------------------------------------------------------------ in one cell

CircuitNames::CellTables& CircuitNames::tables(CellId id) {
    const auto known = tables_.find(id);
    return known != tables_.end() ? known->second : tables_[id];
}

const NameTable& CircuitNames::calls(CellId id) {
    NameTable& table = tables(id).calls;
    const std::vector<Call>& calls = circuit_.cells[id].calls;
    if (!table.is_made()) table = NameTable(calls.size(), line_names(calls));
    return table;
}

NodeId CircuitNames::node_in(CellId id, string_view name) {
    NameTable& table = tables(id).nodes;
    const Cell& cell = circuit_.cells[id];
    if (!table.is_made()) table = NameTable(cell.ports + cell.nodes.size(), node_names(cell));
    const std::uint32_t place = table.find(name, node_names(cell));
    if (place == NameTable::kNone) return kNoId;
    return static_cast<NodeId>(circuit_.shared_nodes.size() + place);
}

const Device* CircuitNames::device_in(CellId id, string_view name) {
    NameTable& table = tables(id).devices;
    const Cell& cell = circuit_.cells[id];
    if (!table.is_made()) table = NameTable(device_count(cell), device_names(cell));
    const std::uint32_t place = table.find(name, device_names(cell));
    return place == NameTable::kNone ? nullptr : &device_at(cell, place);
}

NodeId CircuitNames::shared_node(string_view name) {
    const auto names = [this](size_t k) { return circuit_.shared_nodes[k]; };
    if (!shared_nodes_.is_made()) shared_nodes_ = NameTable(circuit_.shared_nodes.size(), names);
    return shared_nodes_.find(name, names); // (kNone is kNoId)
}

void CircuitNames::make_tables(CellId id) {
    (void)shared_node("");
    (void)calls(id);
    (void)node_in(id, "");
    (void)device_in(id, "");
}

// ----------------------------------------------------- in the instances of a cell

// The instances in `cell` whose full names start `path`, in the order in which HSPICE makes them.
// First the cell itself.
std::vector<CircuitNames::OnPath> CircuitNames::instances(const Cell& cell, const NameTable& calls,
                                                          string_view path) {
    std::vector<OnPath> all;
    all.reserve(8); // (few paths are longer)
    all.emplace_back().cell = &cell;
    for (size_t k = 0; k < all.size(); ++k) {
        const OnPath at = all[k];            // (a copy: the list grows)
        if (at.rest > path.size()) continue; // the whole path is its name
        const NameTable& names = k == 0 ? calls : this->calls(at.call->cell);
        const std::vector<Call>& lines = at.cell->calls;
        const size_t known = all.size();
        const auto add = [&](std::uint32_t place, size_t after) {
            const Call& call = lines[place];
            const OnPath next{&circuit_.cells[call.cell], &call, k, at.rest + after};
            // An earlier one with this name and this cell has the same in it.
            const auto same = [&](const OnPath& earlier) {
                return earlier.rest == next.rest && earlier.cell == next.cell;
            };
            if (std::none_of(all.begin(), all.end(), same)) all.push_back(next);
        };
        names.for_each_start(path.substr(at.rest), line_names(lines), add);
        std::sort(all.begin() + static_cast<std::ptrdiff_t>(known), all.end(),
                  [](const OnPath& a, const OnPath& b) { return a.call < b.call; });
    }
    return all;
}

Way CircuitNames::way_to(const std::vector<OnPath>& all, size_t k) {
    Way way;
    for (; k != 0; k = all[k].above) way.push_back(all[k].call);
    std::reverse(way.begin(), way.end());
    return way;
}

bool CircuitNames::find_instance(const Cell& cell, const NameTable& calls, string_view path,
                                 Way& way) {
    const std::vector<OnPath> all = instances(cell, calls, path);
    for (size_t k = 1; k < all.size(); ++k) {
        if (all[k].rest <= path.size()) continue;
        way = way_to(all, k);
        return true;
    }
    return false;
}

bool CircuitNames::find_node(const Cell& cell, const NameTable& calls, string_view path, Way& way,
                             NodeId& node) {
    const std::vector<OnPath> all = instances(cell, calls, path);
    for (size_t k = 1; k < all.size(); ++k) {
        if (all[k].rest > path.size()) continue;
        node = node_in(all[k].call->cell, path.substr(all[k].rest));
        if (node == kNoId) continue;
        way = way_to(all, k);
        return true;
    }
    return false;
}

const Device* CircuitNames::find_device(const Cell& cell, const NameTable& calls, string_view path,
                                        Way& way) {
    const std::vector<OnPath> all = instances(cell, calls, path);
    size_t longest = 0;
    for (size_t k = 1; k < all.size(); ++k) {
        if (all[k].rest <= path.size() && all[k].rest > all[longest].rest) longest = k;
    }
    if (longest == 0) return nullptr;
    way = way_to(all, longest);
    return device_in(way.back()->cell, path.substr(all[longest].rest));
}

// ------------------------------------------------------- from a cell of the circuit

bool CircuitNames::find_instance(CellId top, string_view path, Way& way) {
    way.clear();
    return path.empty() || find_instance(circuit_.cells[top], calls(top), path, way);
}

bool CircuitNames::find_node(CellId top, string_view path, Way& way, NodeId& node) {
    way.clear();
    node = shared_node(is_ground_name(path) ? "0" : path);
    if (node == kNoId) node = node_in(top, path);
    return node != kNoId || find_node(circuit_.cells[top], calls(top), path, way, node);
}

const Device* CircuitNames::find_device(CellId top, string_view path, Way& way) {
    way.clear();
    const Device* found = device_in(top, path);
    return found != nullptr ? found : find_device(circuit_.cells[top], calls(top), path, way);
}

} // namespace spice
