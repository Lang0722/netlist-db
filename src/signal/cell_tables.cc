#include "signal/cell_tables.h"

#include <algorithm>
#include <numeric>
#include <string_view>
#include <utility>

#include "elab/circuit_names.h"
#include "text/chars.h"

namespace spice::signal {

using std::size_t;
using std::string_view;

namespace {

// So many transistors have their source on a net that is a supply by its pins alone
constexpr Count kManySources = 16;

void add_to(Count& sum, Count n) { sum = add_counts(sum, n); }

size_t index_of(char type) { return type == 'p' ? 1 : 0; }

// A net with the name of a supply that only gates read is a signal.
bool is_read_only(const Uses& uses, char type) {
    const size_t t = index_of(type);
    return uses.all_gates() > 0 && uses.sources[t] == 0 && uses.bodies[t] == 0;
}

} // namespace

void Uses::add(const Uses& other, Count times) {
    for (size_t type : {0, 1}) {
        add_to(sources[type], multiply_counts(other.sources[type], times));
        add_to(drains[type], multiply_counts(other.drains[type], times));
        add_to(gates[type], multiply_counts(other.gates[type], times));
        add_to(bodies[type], multiply_counts(other.bodies[type], times));
    }
}

const Read* CellTable::reads_of(std::uint32_t line) const {
    const auto is_before = [](const Read& read, std::uint32_t l) { return read.line < l; };
    const auto first = std::lower_bound(reads.begin(), reads.end(), line, is_before);
    return reads.data() + (first - reads.begin());
}

size_t CellTable::read_count(std::uint32_t line) const {
    if (reads.empty()) return 0;
    const Read* first = reads_of(line);
    const Read* last = first;
    while (last != reads.data() + reads.size() && last->line == line) ++last;
    return static_cast<size_t>(last - first);
}

CellTables::CellTables(const Circuit& circuit, const Kinds& kinds,
                       const std::vector<std::vector<NodeId>>& joined, bool has_meters)
    : circuit_(circuit), root_ports_(ports_of(circuit, circuit.root_cell)) {
    tables_.resize(circuit.cells.size());
    wires_.resize(circuit.cells.size());
    inner_places_.resize(circuit.cells.size());
    for (CellId id = 0; id < circuit.cells.size(); ++id) {
        read(id, kinds, id < joined.size() ? joined[id] : std::vector<NodeId>{}, has_meters);
    }
    find_shared_supplies();
    // A cell comes after those that it calls, so this goes from the callers down.
    std::vector<std::vector<char>> given(circuit.cells.size());
    for (size_t id = circuit.cells.size(); id-- > 0;) {
        find_supplies(static_cast<CellId>(id), given);
    }
}

bool CellTables::is_wire(CellId id, std::uint32_t line) const {
    const CellTable& table = tables_[id];
    if (wires_[id].resistors == 0 || line >= table.devices ||
        table.kinds[line].does != Does::Join) {
        return false;
    }
    const Device& device = device_at(circuit_.cells[id], line);
    if (!can_be_wire(device)) return false;
    if (wires_[id].is_net) return true; // (also between two ports, which the cells above join)
    const std::vector<NodeId>& nodes = device.nodes;
    return nodes[0] != nodes[1] && net_of(id, nodes[0]) == net_of(id, nodes[1]);
}

bool CellTables::is_stray(CellId id, std::uint32_t line) const {
    const CellTable& table = tables_[id];
    if (wires_[id].capacitors == 0 || line >= table.devices ||
        table.kinds[line].line != RecordKind::Capacitor) {
        return false;
    }
    const Device& device = device_at(circuit_.cells[id], line);
    return device.model == kNoId && static_cast<const PassiveDevice&>(device).has_value;
}

void CellTables::read(CellId id, const Kinds& kinds, const std::vector<NodeId>& joined,
                      bool has_meters) {
    const Cell& cell = circuit_.cells[id];
    CellTable& table = tables_[id];
    for_each_list(cell, [&](const auto& list) {
        for (const Device& device : list) {
            const DeviceKind kind = kinds.of(device);
            if (kind.does == Does::Switch) add_to(table.transistors, 1);
            if (kind.does == Does::Unknown) table.has_unknown = true;
            table.kinds.push_back(kind);
        }
    });
    table.devices = static_cast<std::uint32_t>(table.kinds.size());
    for (const Call& call : cell.calls) {
        const CellTable& below = tables_[call.cell];
        const DeviceKind& kind = kinds.of(call);
        add_to(table.transistors, kind.does == Does::Switch ? 1 : below.transistors);
        if (below.has_unknown && kind.does == Does::Cell) table.has_unknown = true;
        table.kinds.push_back(kind);
    }
    // (The cells that a cell calls come before it.)
    wires_[id] = find_wires(circuit_, id, table.kinds, wires_, joined, has_meters);
    join_inner_nodes(id);
    table.pins = CellPins(
        circuit_, cell, [this](CellId below, NodeId port) { return tables_[below].pins.has(port); },
        [this, id](NodeId node) { return net_of(id, node); });
    table.reads = reads_of(circuit_, id);
    for (Read& read : table.reads) read.node = net_of(id, read.node);
    table.has_shared.resize(shared());
    for (NodeId node = 0; node < shared(); ++node) {
        table.has_shared[node] =
            table.pins.has(node) ||
            std::any_of(table.reads.begin(), table.reads.end(),
                        [node](const Read& read) { return read.node == node; }) ||
            std::any_of(cell.calls.begin(), cell.calls.end(),
                        [&](const Call& call) { return tables_[call.cell].has_shared[node]; });
    }
    for (NodeId node = 0; node < shared() + cell.ports; ++node) {
        table.uses.push_back(uses_of(id, node));
    }
    for (const size_t type : {size_t{0}, size_t{1}}) {
        for (NodeId node = 0; node < shared(); ++node) {
            table.has_channel[type].push_back(
                table.uses[node].channels(type) > 0 ||
                std::any_of(cell.calls.begin(), cell.calls.end(), [&](const Call& call) {
                    return tables_[call.cell].has_channel[type][node];
                }));
        }
    }
}

// The nodes in instances that lines of the cell name (`C1 X1.n 0 1p`): where wires join such a node
// to a port of its instance, or to another node there, it is the net of that one.
void CellTables::join_inner_nodes(CellId id) {
    const Cell& cell = circuit_.cells[id];
    if (cell.inner_nodes.empty()) return;
    const size_t own = shared() + cell.ports, inner = own + cell.nodes.size();
    std::vector<NodeId>& net_of = wires_[id].net_of;
    std::vector<std::pair<FlatNode, NodeId>>& places = inner_places_[id];
    struct Step {
        const Cell* cell;
        CellId id;
        const Call* call; // that made it
        FlatNode first;   // its first node, in the cell where this starts
    };
    for (size_t k = 0; k < cell.inner_nodes.size(); ++k) {
        std::vector<Step> way = {Step{&cell, id, nullptr, 0}};
        NodeId node = 0;
        const auto go_in = [&](FlatNode place) { // counted from the last one of `way`
            do {
                const Step above = way.back();
                const Call& call = above.cell->call_with(place, &Call::first_node);
                place -= call.first_node;
                way.push_back(Step{&circuit_.cells[call.cell], call.cell, &call,
                                   above.first + call.first_node});
            } while (place >= way.back().cell->nodes.size());
            node = static_cast<NodeId>(shared() + way.back().cell->ports + place);
        };
        go_in(cell.inner_nodes[k]);
        while (way.size() > 1) {
            const Step& at = way.back();
            node = this->net_of(at.id, node);
            const size_t ports = shared() + at.cell->ports;
            if (node < shared()) break;
            if (node < ports) {
                node = at.call->nodes[node - shared()];
                way.pop_back();
                if (way.size() > 1 || node < inner) continue;
                go_in(cell.inner_nodes[node - inner]); // (`X2 X1.n b cell`)
            } else if (node >= ports + at.cell->nodes.size()) {
                go_in(at.cell->inner_nodes[node - ports - at.cell->nodes.size()]);
            } else {
                break;
            }
        }
        const auto self = static_cast<NodeId>(inner + k);
        NodeId stands = self;
        if (way.size() == 1 || node < shared()) {
            stands = this->net_of(id, node);
        } else {
            const FlatNode place = way.back().first + (node - shared() - way.back().cell->ports);
            const auto known = std::find_if(places.begin(), places.end(),
                                            [&](const auto& one) { return one.first == place; });
            if (known == places.end()) {
                places.emplace_back(place, self);
            } else {
                stands = known->second;
            }
        }
        if (stands == self) continue;
        if (net_of.empty()) {
            net_of.resize(node_count(circuit_, cell));
            std::iota(net_of.begin(), net_of.end(), NodeId{0});
        }
        net_of[self] = stands;
    }
    std::sort(places.begin(), places.end());
}

NodeId CellTables::inner_node(CellId id, FlatNode place) const {
    const std::vector<std::pair<FlatNode, NodeId>>& places = inner_places_[id];
    const auto named = std::lower_bound(places.begin(), places.end(), std::pair{place, NodeId{0}});
    return named == places.end() || named->first != place ? kNoId : named->second;
}

Uses CellTables::uses_of(CellId id, NodeId node) const {
    const CellTable& table = tables_[id];
    const Cell& cell = circuit_.cells[id];
    Uses uses;
    for (const Pin pin : table.pins.on(node)) {
        const DeviceKind& kind = table.kinds[pin.line];
        const size_t type = index_of(kind.type);
        if (kind.does == Does::Switch) {
            if (pin.place == kind.first) add_to(uses.drains[type], 1);
            if (pin.place == kind.second) add_to(uses.sources[type], 1);
            if (pin.place == kind.gate) add_to(uses.gates[type], 1);
            if (pin.place == kind.body) add_to(uses.bodies[type], 1);
        } else if (kind.does == Does::Cell) {
            const CellId below = cell.calls[pin.line - table.devices].cell;
            uses.add(tables_[below].uses[shared() + pin.place]);
        }
    }
    return uses;
}

// ---------------------------------------------------------------- supplies

// The ground and the `.global` nets
void CellTables::find_shared_supplies() {
    shared_supplies_.assign(shared(), 0);
    shared_supplies_[kGround] = 'n';
    for (NodeId node = 1; node < shared(); ++node) {
        Uses uses;
        for (CellId id = 0; id < tables_.size(); ++id) {
            // (the copies of a cell that the root does not reach are 0)
            uses.add(tables_[id].uses[node], std::max<Count>(circuit_.cells[id].copies, 1));
        }
        const string_view name = circuit_.shared_nodes[node];
        const char type = supply_type(name);
        if (!is_read_only(uses, type)) shared_supplies_[node] = type;
        for (const size_t t : {size_t{0}, size_t{1}}) {
            const Count others =
                add_counts(add_counts(uses.drains[t], uses.channels(1 - t)), uses.all_gates());
            if (type == 0 && uses.bodies[t] > 0 && uses.sources[t] >= kManySources &&
                others <= uses.sources[t] / 8) {
                shared_supplies_[node] = t == 1 ? 'p' : 'n';
            }
        }
    }
}

// The nodes of a cell. `given`: what the callers of each cell have on its ports, the type of a
// supply, 0 for what none of them names, and '-' where one has a signal.
void CellTables::find_supplies(CellId id, std::vector<std::vector<char>>& given) {
    const Cell& cell = circuit_.cells[id];
    CellTable& table = tables_[id];
    std::vector<char>& supplies = table.supplies;
    supplies = shared_supplies_;
    supplies.resize(node_count(circuit_, cell), 0);
    for (std::uint32_t k = 0; k < cell.ports; ++k) {
        const auto node = static_cast<NodeId>(shared() + k);
        const string_view name = port_name_at(cell, k);
        const Uses& uses = table.uses[node];
        char type = is_ground_name(name) ? 'n' : supply_type(name);
        if (is_read_only(uses, type)) type = 0;
        if (type == 0 && !given[id].empty() && given[id][k] != '-') type = given[id][k];
        supplies[node] = type;
    }
    guess_rails(id);
    for (size_t k = 0; k < cell.nodes.size(); ++k) {
        const auto node = static_cast<NodeId>(shared() + cell.ports + k);
        supplies[node] = supply_of(id, node, cell.nodes[k]);
    }
    for (const Call& call : cell.calls) {
        // (a test bench that nobody runs says nothing about the cells of the circuit)
        if (cell.copies == 0 && circuit_.cells[call.cell].copies > 0) continue;
        std::vector<char>& ports = given[call.cell];
        ports.resize(call.nodes.size(), 0);
        for (size_t k = 0; k < call.nodes.size(); ++k) {
            const char type = supplies[net_of(id, call.nodes[k])];
            if (type == 0 || (ports[k] != 0 && ports[k] != type)) {
                ports[k] = '-';
            } else {
                ports[k] = type;
            }
        }
    }
}

// The ports of a cell whose supplies have no name, here or above: where the most transistors of one
// type meet, and no gate and none of the other type. An output has both, and a bit line has fewer.
void CellTables::guess_rails(CellId id) {
    CellTable& table = tables_[id];
    const auto pins = static_cast<NodeId>(table.uses.size());
    Uses all;
    for (NodeId node = 0; node < pins; ++node) all.add(table.uses[node]);
    if (all.channels(0) == 0 || all.channels(1) == 0) return;
    for (const size_t type : {size_t{0}, size_t{1}}) {
        const char supply = type == 1 ? 'p' : 'n';
        NodeId best = kNoId;
        Count most = 0;
        bool is_known = false;
        for (NodeId node = 0; node < pins; ++node) {
            const Uses& uses = table.uses[node];
            const Count own = uses.channels(type);
            const bool has_one = node < shared() ? table.has_channel[type][node] : own > 0;
            if (has_one && table.supplies[node] == supply) is_known = true;
            if (own == 0) continue;
            if (table.supplies[node] != 0 || uses.channels(1 - type) > 0 || uses.all_gates() > 0) {
                continue;
            }
            if (own == most) best = kNoId; // (two that are alike)
            if (own > most) best = node, most = own;
        }
        if (!is_known && best != kNoId) table.supplies[best] = supply;
    }
}

// A node of its own: by its name, by a source that holds it, or by what is on it
char CellTables::supply_of(CellId id, NodeId node, string_view name) const {
    const CellTable& table = tables_[id];
    const char named = supply_type(name);
    const CellPins::Range pins = table.pins.on(node);
    if (named == 0 && pins.size() < 2) return 0;
    const Uses uses = uses_of(id, node);
    if (named != 0) {
        return is_read_only(uses, named) ? '\0' : named;
    }
    const bool is_held = std::any_of(pins.begin(), pins.end(), [&](const Pin& pin) {
        return table.kinds[pin.line].does == Does::Hold;
    });
    for (const size_t t : {size_t{0}, size_t{1}}) {
        const char type = t == 1 ? 'p' : 'n';
        const Count others = add_counts(uses.channels(1 - t), uses.all_gates());
        // `V1 supply 0 0.8`, with a well or the sources of transistors on it
        if (is_held && others == 0 && (uses.bodies[t] > 0 || uses.sources[t] > 0)) return type;
        if (others == 0 && uses.bodies[t] > 0 && uses.channels(t) >= kManySources) return type;
        if (uses.sources[t] >= kManySources &&
            add_counts(others, uses.drains[t]) <= uses.sources[t] / 8 && is_rail(id, node, t)) {
            return type;
        }
    }
    return 0;
}

// Whether `node`, with the sources of many transistors of one type on it, is the supply of gates:
// each of them has a transistor of the other type with the same gate on its drain. Those on a bit
// line have not.
bool CellTables::is_rail(CellId id, NodeId node, size_t type) const {
    const CellTable& table = tables_[id];
    const Cell& cell = circuit_.cells[id];
    const auto net_at = [&](std::uint32_t line, std::uint8_t place) {
        return net_of(id, line < table.devices ? device_at(cell, line).nodes[place]
                                               : cell.calls[line - table.devices].nodes[place]);
    };
    size_t seen = 0, pairs = 0;
    for (const Pin pin : table.pins.on(node)) {
        const DeviceKind& kind = table.kinds[pin.line];
        if (kind.does == Does::Cell) { // (its port has the name of a supply)
            const CellId below = cell.calls[pin.line - table.devices].cell;
            const Uses& uses = tables_[below].uses[shared() + pin.place];
            if (uses.sources[type] > 0) ++seen, ++pairs;
        }
        if (kind.does != Does::Switch || pin.place != kind.second) continue;
        ++seen;
        const NodeId drain = net_at(pin.line, kind.first), gate = net_at(pin.line, kind.gate);
        const CellPins::Range others = table.pins.on(drain);
        if (others.size() > 50) continue;
        pairs += std::any_of(others.begin(), others.end(), [&](const Pin& other) {
            const DeviceKind& o = table.kinds[other.line];
            return o.does == Does::Switch && index_of(o.type) != type && other.place != o.gate &&
                   other.place != o.body && net_at(other.line, o.gate) == gate;
        });
        if (seen >= 64) break;
    }
    return pairs * 4 >= seen;
}

} // namespace spice::signal
