#include "signal/ties.h"

#include <algorithm>
#include <utility>

namespace spice::signal {

using std::size_t;

TieTable::TieTable(Blocks& blocks, CellId top)
    : blocks_(blocks), tables_(blocks.tables()), flat_(blocks.tables(), top) {}

void TieTable::open(Place at) {
    for (; at != 0; at = flat_.above(at)) opened_.push_back(at);
}

const BlockModel* TieTable::model_at(Place above, std::uint32_t call) {
    const BlockModel* model = blocks_.model(flat_.cell(above).calls[call].cell);
    if (model == nullptr || flat_.is_named_inside(above, call)) return nullptr;
    if (!opened_.empty()) {
        const Place at = flat_.child(above, call);
        if (std::find(opened_.begin(), opened_.end(), at) != opened_.end()) return nullptr;
    }
    return model;
}

const BlockModel& TieTable::model_of(const PinAt& pin) const {
    const Cell& cell = flat_.cell(pin.place);
    return *blocks_.model(cell.calls[pin.line - flat_.table(pin.place).devices].cell);
}

const Ties& TieTable::on(Net net) {
    if (const Ties* known = ties_.find(net)) return *known;
    Ties made;
    for_each_pin(net, [&](const PinAt& pin, const DeviceKind& kind, const BlockModel* model) {
        if (model != nullptr) {
            add_block(net, pin, *model, made);
        } else {
            add_device(net, pin, kind, made);
        }
    });
    return ties_.add(net, std::move(made));
}

// ------------------------------------------------------------- one pin of a net

void TieTable::add_device(Net net, const PinAt& pin, const DeviceKind& kind, Ties& ties) {
    if (kind.does == Does::Unknown) { // (it can have one pin alone)
        ties.unknown.push_back(pin);
        return;
    }
    const auto at_place = [&pin](std::uint8_t place) {
        return PinAt{pin.place, pin.line, place};
    };
    const bool is_end = pin.pin == kind.first || pin.pin == kind.second;
    const CellTable& table = flat_.table(pin.place);
    // What its value reads comes after its nodes.
    const size_t reads = pin.line < table.devices ? table.read_count(pin.line) : 0;
    const size_t nodes = reads == 0 ? 0 : device_at(flat_.cell(pin.place), pin.line).nodes.size();
    if (reads > 0 && pin.pin >= nodes) {
        ties.is_read = true;
        return;
    }
    Link link;
    link.at = pin;
    link.far = at_place(pin.pin == kind.first ? kind.second : kind.first);
    if (is_end) link.to = flat_.net_at(link.far);
    switch (kind.does) {
    case Does::Switch: {
        if (pin.pin == kind.gate) ties.is_read = true;
        if (!is_end || link.to == net) return;
        const Gate gate{flat_.net_at(at_place(kind.gate)), kind.type, at_place(kind.gate)};
        const char rail = flat_.supply(gate.net);
        if (rail != 0 && rail == kind.type) return; // it is always off
        link.type = kind.type == 0 ? '?' : kind.type;
        if (rail == 0) link.gates.push_back(gate);
        break;
    }
    case Does::Join:
        if (!is_end || link.to == net) return;
        for (size_t k = 0; k < reads; ++k) { // `R1 a b r='v(on)>0.5?1:1g'`: a switch
            const PinAt at{pin.place, pin.line, static_cast<std::uint32_t>(nodes + k)};
            link.type = '?';
            link.gates.push_back(Gate{flat_.net_at(at), 0, at});
        }
        break;
    case Does::Clamp: // (not those that protect a pin)
        if (!is_end || link.to == net || flat_.supply(link.to) != 0) return;
        break;
    case Does::Hold:
        if (!is_end || link.to == net) return;
        if (flat_.supply(link.to) != 0) {
            ties.sources.push_back(pin);
            return;
        }
        break;
    case Does::Feed:
        if (is_end) ties.sources.push_back(pin);
        return;
    case Does::Follow:
        if (is_end) {
            ties.sources.push_back(pin);
        } else {
            ties.is_read = true;
        }
        return;
    case Does::Couple:
        if (is_end && link.to != net) ties.capacitors.push_back(link.far);
        return;
    case Does::Unknown:
    case Does::Nothing:
    case Does::Cell: return;
    }
    ties.links.push_back(std::move(link));
}

void TieTable::add_block(Net net, const PinAt& pin, const BlockModel& model, Ties& ties) {
    const PinModel& own = model.pins[pin.pin];
    if (own.drives) ties.blocks.push_back(pin);
    if (own.is_read || own.ends) ties.is_read = true;
    if (own.ends) ties.ends.push_back(pin);
    for (const ModelJoin& join : own.joins) {
        Link link;
        link.at = pin;
        link.far = PinAt{pin.place, pin.line, join.to};
        link.to = flat_.net_at(link.far);
        if (link.to == net) continue;
        size_t off = 0;
        for (const ModelGate& g : join.gates) {
            const char type = g.type == 0 ? '?' : g.type;
            link.type = link.type == '-' || link.type == type ? type : 'b';
            const PinAt at{pin.place, pin.line, g.node};
            const Gate gate{flat_.net_at(at), g.type, at};
            const char rail = flat_.supply(gate.net);
            if (rail == 0) link.gates.push_back(gate);
            if (rail != 0 && rail == g.type) ++off;
        }
        if (off > 0 && off == join.gates.size()) continue;
        ties.links.push_back(std::move(link));
    }
}

} // namespace spice::signal
