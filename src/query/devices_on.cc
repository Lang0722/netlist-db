#include "query/devices_on.h"

#include <algorithm>
#include <numeric>
#include <utility>

#include "elab/circuit_names.h"
#include "query/device_row.h"
#include "query/show.h"

namespace spice::query {

using signal::Does;
using signal::Place;
using std::size_t;
using std::string;

namespace {

template <class T>
bool has(const std::vector<T>& list, T item) {
    return std::find(list.begin(), list.end(), item) != list.end();
}

template <class T>
void add_new(std::vector<T>& list, T item) {
    if (!has(list, item)) list.push_back(item);
}

} // namespace

DevicesOn::DevicesOn(SignalQuestion& question, Place scope, std::vector<AskedPin> asked,
                     string kind, bool has_wholes)
    : q_(question), tables_(question.signals().tables()), asked_(std::move(asked)),
      kind_(std::move(kind)), has_wholes_(has_wholes) {
    signal::Flat& flat = q_.flat();
    start_.cell = flat.cell_id(scope);
    for (const AskedPin& pin : asked_) {
        start_.nodes.push_back(q_.nodes_in(scope, pin.net));
        const Place home = flat.home(pin.net);
        if (!q_.is_in(home, scope)) continue;
        start_.at = scope;
        for (Place at = home; at != scope; at = flat.above(at)) {
            add_new(ways_[flat.above(at)], flat.call(at));
        }
    }
}

// ------------------------------------------------------------ the lines of a cell

std::vector<std::uint32_t> DevicesOn::lines_near(const Spot& spot) const {
    const signal::CellTable& table = tables_[spot.cell];
    std::vector<std::uint32_t> lines;
    if (spot.is_whole) { // (such a subckt is small)
        lines.resize(table.kinds.size());
        std::iota(lines.begin(), lines.end(), 0u);
        return lines;
    }
    // Those on the net that has the fewest here
    const size_t calls = table.kinds.size() - table.devices;
    size_t fewest = 0, least = ~size_t{0};
    for (size_t k = 0; k < spot.nodes.size(); ++k) {
        size_t pins = 0;
        for (const NodeId node : spot.nodes[k]) {
            pins += table.pins.on(node).size() + (node < tables_.shared() ? calls : 0);
        }
        if (pins < least) least = pins, fewest = k;
    }
    const std::vector<Call>& cells = q_.signals().circuit().cells[spot.cell].calls;
    for (const NodeId node : spot.nodes[fewest]) {
        tables_.for_each_pin(spot.cell, node,
                             [&](std::uint32_t line, std::uint32_t) { lines.push_back(line); });
        if (node >= tables_.shared()) continue;
        // (of a subckt around one device `for_each_pin` knows the ports alone. Inside it can have a
        // bulk on the ground)
        for (size_t k = 0; k < cells.size(); ++k) {
            if (tables_[cells[k].cell].has_shared[node]) {
                lines.push_back(table.devices + static_cast<std::uint32_t>(k));
            }
        }
    }
    const auto way = spot.at == kNowhere ? ways_.end() : ways_.find(spot.at);
    if (way != ways_.end()) {
        for (const std::uint32_t call : way->second) lines.push_back(table.devices + call);
    }
    std::sort(lines.begin(), lines.end());
    lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
    return lines;
}

bool DevicesOn::has_name(CellId id, std::uint32_t line, std::uint32_t pin,
                         const string& name) const {
    if (name.empty() || same_name(q_.signals().pin_name(id, line, pin), name)) return true;
    // (`g` of an X line, whose subckt calls it `gate`)
    return signal::terminal_name(tables_[id].kinds[line], pin) == name;
}

bool DevicesOn::is_on(const Spot& spot, std::uint32_t line, Names* pins) const {
    const signal::CellTable& table = tables_[spot.cell];
    const Cell& cell = q_.signals().circuit().cells[spot.cell];
    const bool is_call = line >= table.devices;
    const std::vector<NodeId>& nodes =
        is_call ? cell.calls[line - table.devices].nodes : device_at(cell, line).nodes;
    const size_t reads = is_call ? 0 : table.read_count(line);
    // (a dummy with both ends on one net is no part of the device that its subckt is)
    const signal::DeviceKind& kind = table.kinds[line];
    const bool is_dummy = kind.first < nodes.size() && kind.second < nodes.size() &&
                          tables_.net_of(spot.cell, nodes[kind.first]) ==
                              tables_.net_of(spot.cell, nodes[kind.second]);
    const bool is_inside = spot.is_whole && kind.line == spot.whole_kind && !is_dummy;
    if (pins != nullptr) pins->assign(asked_.size(), string());
    for (size_t k = 0; k < asked_.size(); ++k) {
        bool is_on = false, has_other = false;
        for (size_t pin = 0; pin < nodes.size() + reads; ++pin) {
            const NodeId node = pin < nodes.size()
                                    ? tables_.net_of(spot.cell, nodes[pin])
                                    : table.reads_of(line)[pin - nodes.size()].node;
            if (!has(spot.nodes[k], node)) continue;
            const auto place = static_cast<std::uint32_t>(pin);
            if (!has_name(spot.cell, line, place, asked_[k].pin)) {
                has_other = true;
                continue;
            }
            if (pins != nullptr) {
                string& names = (*pins)[k];
                names += (is_on ? ", " : "") + q_.signals().pin_name(spot.cell, line, place);
            }
            is_on = true;
        }
        if (is_on) continue;
        if (!is_inside || has_other) return false;
        if (pins != nullptr) (*pins)[k] = spot.whole_pins[k];
    }
    return true;
}

bool DevicesOn::is_wanted(CellId id, std::uint32_t line) const {
    if (kind_.empty()) return true;
    const Device& device = device_at(q_.signals().circuit().cells[id], line);
    // (an X line without its subckt is an `instance`, and also what the name of the subckt says)
    return kind_name(device.line->kind(), device.name()) == kind_ ||
           kind_name(tables_[id].kinds[line].line, device.name()) == kind_;
}

template <class OnDevice, class OnCall>
void DevicesOn::for_each_line(const Spot& spot, Names* pins, OnDevice on_device, OnCall on_call) {
    for (const std::uint32_t line : lines_near(spot)) {
        if (line >= tables_[spot.cell].devices) {
            Spot below;
            if (enter(spot, line, pins, below) && !on_call(line, below)) return;
            continue;
        }
        // (a resistor that is a wire of the net is part of it)
        if (tables_.is_wire(spot.cell, line) || !is_wanted(spot.cell, line)) continue;
        if (is_on(spot, line, pins) && !on_device(line)) return;
    }
}

// --------------------------------------------------------------- the instances

bool DevicesOn::is_on_way(Place at, std::uint32_t call) const {
    const auto way = ways_.find(at);
    return way != ways_.end() && has(way->second, call);
}

bool DevicesOn::enter(const Spot& spot, std::uint32_t line, Names* pins, Spot& below) {
    const signal::CellTable& table = tables_[spot.cell];
    const std::uint32_t number = line - table.devices;
    const Call& call = q_.signals().circuit().cells[spot.cell].calls[number];
    signal::Flat& flat = q_.flat();
    below.cell = call.cell;
    if (spot.at != kNowhere && is_on_way(spot.at, number)) below.at = flat.child(spot.at, number);
    if (has_wholes_ && table.kinds[line].does != Does::Cell && is_on(spot, line, pins)) {
        below.is_whole = true;
        below.whole_kind = table.kinds[line].line;
        if (pins != nullptr) below.whole_pins = *pins;
    }
    bool can_have = true;
    for (size_t k = 0; k < asked_.size(); ++k) {
        below.nodes.emplace_back();
        std::vector<NodeId>& nodes = below.nodes.back();
        if (below.at != kNowhere) {
            nodes = q_.nodes_in(below.at, asked_[k].net);
            can_have = can_have && (!nodes.empty() || q_.is_in(flat.home(asked_[k].net), below.at));
            continue;
        }
        const auto add = [&](NodeId node) { add_new(nodes, tables_.net_of(call.cell, node)); };
        for (const NodeId node : spot.nodes[k]) {
            if (node < tables_.shared() && tables_[call.cell].has_shared[node]) add(node);
        }
        for (size_t port = 0; port < call.nodes.size(); ++port) {
            if (has(spot.nodes[k], tables_.net_of(spot.cell, call.nodes[port]))) {
                add(static_cast<NodeId>(tables_.shared() + port));
            }
        }
        can_have = can_have && !nodes.empty();
    }
    return can_have || below.is_whole;
}

std::vector<std::uint32_t> DevicesOn::key_of(const Spot& spot) const {
    std::vector<std::uint32_t> key = {
        spot.cell, spot.at, spot.is_whole ? 1 + static_cast<std::uint32_t>(spot.whole_kind) : 0};
    for (const std::vector<NodeId>& nodes : spot.nodes) {
        key.push_back(static_cast<std::uint32_t>(nodes.size()));
        key.insert(key.end(), nodes.begin(), nodes.end());
    }
    return key;
}

Count DevicesOn::count(const Spot& spot) {
    std::vector<std::uint32_t> key;
    if (spot.at == kNowhere) {
        key = key_of(spot);
        const auto known = counts_.find(key);
        if (known != counts_.end()) return known->second;
    }
    Count count = 0;
    for_each_line(
        spot, nullptr,
        [&](std::uint32_t) {
            count = add_counts(count, 1);
            return true;
        },
        [&](std::uint32_t, const Spot& below) {
            count = add_counts(count, this->count(below));
            return true;
        });
    if (spot.at == kNowhere) counts_.emplace(std::move(key), count);
    return count;
}

void DevicesOn::add_rows(const Spot& spot, const Instance& at, Count& skip, size_t most,
                         std::vector<DeviceRow>& rows) {
    const Circuit& circuit = q_.signals().circuit();
    const std::uint32_t devices = tables_[spot.cell].devices;
    Names pins;
    for_each_line(
        spot, &pins,
        [&](std::uint32_t line) {
            if (rows.size() >= most) return false;
            if (skip > 0) {
                --skip;
                return true;
            }
            rows.push_back(device_row(circuit, at, line));
            rows.back().pins = pins;
            return true;
        },
        [&](std::uint32_t line, const Spot& below) {
            if (rows.size() >= most) return false;
            const Count inside = count(below);
            if (skip >= inside) {
                skip -= inside;
            } else {
                const auto child = circuit.child(at, at.cell->calls[line - devices]);
                add_rows(below, child, skip, most, rows);
            }
            return true;
        });
}

} // namespace spice::query
