#include "signal/supplies.h"

#include <algorithm>
#include <cstddef>
#include <utility>

#include "signal/net_list.h"

namespace spice::signal {

using std::size_t;

namespace {

constexpr size_t kMostSupplies = 100; // that a search for a source goes through

// The other one of the two pins that meet
std::uint8_t other_end(const DeviceKind& kind, std::uint32_t place) {
    return place == kind.first ? kind.second : kind.first;
}

} // namespace

// Of a device, or of a cell that is one
bool SupplyTable::is_maker(CellId id, NodeId node, std::uint32_t line, std::uint32_t place) const {
    const CellTable& table = tables_[id];
    const Cell& cell = tables_.circuit().cells[id];
    const DeviceKind& kind = table.kinds[line];
    if (place != kind.first && place != kind.second) return false;
    const std::vector<NodeId>& nodes = line < table.devices
                                           ? device_at(cell, line).nodes
                                           : cell.calls[line - table.devices].nodes;
    // (a bond pad that the netlist does not have: an X line with one net)
    if (other_end(kind, place) >= nodes.size()) return false;
    const NodeId other = tables_.net_of(id, nodes[other_end(kind, place)]);
    if (other == node) return kind.does == Does::Feed || kind.does == Does::Follow;
    switch (kind.does) {
    case Does::Feed:
    case Does::Follow:
    case Does::Hold: return true;
    case Does::Switch: {
        if (other != kGround && tables_.supply(id, other) != 0) return true;
        // (as a diode, or with its gate at the other phase of the pump)
        const NodeId gate = tables_.net_of(id, nodes[kind.gate]);
        return is_pumped(id, other) && (gate == other || gate == node || is_pumped(id, gate));
    }
    case Does::Join: return other != kGround && tables_.supply(id, other) != 0;
    case Does::Clamp: return is_pumped(id, other);
    default: return false;
    }
}

// Whether a capacitor of the cell leads from a signal to another one: a stage of a charge pump
bool SupplyTable::is_pumped(CellId id, NodeId node) const {
    if (tables_.supply(id, node) != 0) return false;
    const CellTable& table = tables_[id];
    const Cell& cell = tables_.circuit().cells[id];
    bool is_one = false;
    tables_.for_each_pin(id, node, [&](std::uint32_t line, std::uint32_t pin) {
        const DeviceKind& kind = table.kinds[line];
        if (is_one || kind.does != Does::Couple || tables_.is_stray(id, line) ||
            (pin != kind.first && pin != kind.second)) {
            return;
        }
        const std::vector<NodeId>& nodes = line < table.devices
                                               ? device_at(cell, line).nodes
                                               : cell.calls[line - table.devices].nodes;
        const NodeId other = tables_.net_of(id, nodes[other_end(kind, pin)]);
        is_one = other != node && tables_.supply(id, other) == 0;
    });
    return is_one;
}

// Whether there is one in the cell or below
bool SupplyTable::has_maker(CellId id, NodeId node) {
    const std::uint64_t key = std::uint64_t{id} << 32 | node;
    std::uint32_t known = 0;
    if (has_maker_.find(key, known)) return known != 0;
    const CellTable& table = tables_[id];
    const Cell& cell = tables_.circuit().cells[id];
    bool has_one = false;
    tables_.for_each_pin(id, node, [&](std::uint32_t line, std::uint32_t pin) {
        if (has_one) return;
        has_one = table.kinds[line].does == Does::Cell
                      ? has_maker(cell.calls[line - table.devices].cell, pin)
                      : is_maker(id, node, line, pin);
    });
    has_maker_.insert(key, has_one ? 1 : 0);
    return has_one;
}

void SupplyTable::add_makers(Place at, NodeId node, Makers& makers) {
    Flat& flat = ties_.flat();
    const CellId id = flat.cell_id(at);
    const CellTable& table = tables_[id];
    tables_.for_each_pin(id, node, [&](std::uint32_t line, std::uint32_t pin) {
        if (table.kinds[line].does != Does::Cell) {
            if (is_maker(id, node, line, pin)) add_maker(PinAt{at, line, pin}, makers);
            return;
        }
        const std::uint32_t call = line - table.devices;
        if (!has_maker(flat.cell(at).calls[call].cell, pin)) return;
        const BlockModel* model = ties_.model_at(at, call);
        if (model != nullptr && model->pins[pin].drives) {
            makers.sources.push_back(PinAt{at, line, pin});
        } else { // (a regulator that is a block: to the block its output is a supply, no signal)
            add_makers(flat.child(at, call), pin, makers);
        }
    });
}

void SupplyTable::add_maker(const PinAt& pin, Makers& makers) {
    Flat& flat = ties_.flat();
    const DeviceKind& kind = flat.table(pin.place).kinds[pin.line];
    Stage::Pass pass;
    pass.at = pin;
    pass.far = PinAt{pin.place, pin.line, other_end(kind, pin.pin)};
    pass.to = flat.net_at(pass.far);
    const bool is_between = flat.node(pass.to) != kGround && flat.supply(pass.to) != 0;
    if (kind.does == Does::Feed || kind.does == Does::Follow ||
        (kind.does == Does::Hold && !is_between)) {
        makers.sources.push_back(pin);
        return;
    }
    if (pass.to == flat.net_at(pin)) return; // (two ports that are one net outside)
    if (kind.does == Does::Switch) {
        const PinAt gate{pin.place, pin.line, kind.gate};
        const Net net = flat.net_at(gate);
        const char rail = flat.supply(net);
        if (rail != 0 && rail == kind.type) return; // it is always off
        if (rail == 0) pass.gates.push_back(Gate{net, kind.type, gate});
    }
    const auto is_same = [&](const Stage::Pass& known) {
        return known.to == pass.to && known.gates.size() == pass.gates.size() &&
               (known.gates.empty() || known.gates[0].net == pass.gates[0].net);
    };
    if (std::any_of(makers.passes.begin(), makers.passes.end(), is_same)) return;
    makers.passes.push_back(std::move(pass));
}

const SupplyTable::Makers& SupplyTable::of(Net net) {
    if (const Makers* known = makers_.find(net)) return *known;
    Makers made;
    ties_.flat().for_each_level(net, [&](Place at, NodeId node) { add_makers(at, node, made); });
    return makers_.add(net, std::move(made));
}

bool SupplyTable::is_made(Net net, Net without) {
    std::vector<Net> nets = {without, net};
    for (size_t k = 1; k < nets.size() && k < kMostSupplies; ++k) {
        if (ties_.flat().leads_outside(nets[k])) return true;
        const Makers& makers = of(nets[k]);
        if (!makers.sources.empty()) return true;
        for (const Stage::Pass& pass : makers.passes) {
            if (!contains(nets, pass.to)) nets.push_back(pass.to);
        }
    }
    return false;
}

} // namespace spice::signal
