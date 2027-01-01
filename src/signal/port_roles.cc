#include "signal/port_roles.h"

#include <algorithm>
#include <cstddef>

#include "elab/circuit_names.h"
#include "signal/drivers.h"
#include "signal/net_list.h"

namespace spice::signal {

namespace {

constexpr std::size_t kMostRead = 50; // nets, from a port that the cell drives and reads

// Whether `net` is among what decides another one
bool follows(const Decision& other, Net net) {
    return std::any_of(other.drivers.begin(), other.drivers.end(), [&](const Driver& driver) {
        return std::any_of(driver.inputs.begin(), driver.inputs.end(),
                           [&](const Input& input) { return input.net == net; });
    });
}

// What a driver in the cell makes of the port `net`
PortRole role_of(Drivers& drivers, Net net, const Driver& driver) {
    switch (driver.through) {
    case Through::Gates:
    case Through::Source:
    case Through::Follow: return PortRole::Out;
    case Through::Block:
        return drivers.ties().pin_model(driver.at).is_fed ? PortRole::Both : PortRole::Out;
    case Through::Pass: {
        // (the output of a multiplexer, and not a bit line)
        const Decision& other = drivers.decide(driver.pass->to);
        const bool is_gate =
            other.up && other.down && other.loop.empty() && !follows(other, net);
        return is_gate ? PortRole::Out : PortRole::Both;
    }
    case Through::Capacitor:
    case Through::Unknown: break;
    }
    return PortRole::Both;
}

// Whether the cell takes a signal from `net` that does not come back to it: the output of a
// regulator goes to its own amplifier, and the pad of an input buffer to other nets.
bool is_taken_in(Drivers& drivers, Net net) {
    std::vector<Net> nets, next;
    drivers.followers(net, nets);
    for (std::size_t k = 0; k < nets.size() && nets.size() < kMostRead; ++k) {
        if (nets[k] == net) return false;
        drivers.followers(nets[k], next);
        for (const Net follower : next) {
            if (!contains(nets, follower)) nets.push_back(follower);
        }
    }
    return !nets.empty();
}

// Of a transistor between two supplies, the one at its drain is made by it.
bool is_made(Drivers& drivers, const Driver& driver) {
    if (driver.through != Through::Pass) return true;
    const DeviceKind& kind = drivers.flat().table(driver.at.place).kinds[driver.at.line];
    return !driver.pass->gates.empty() && driver.at.pin == kind.first;
}

// `is_well`: the body of a transistor is on it
PortRole role_of(Drivers& drivers, Net net, bool is_well) {
    const Decision& decision = drivers.decide(net);
    if (drivers.flat().supply(net) != 0) {
        const bool is_out =
            std::any_of(decision.drivers.begin(), decision.drivers.end(),
                        [&](const Driver& driver) { return is_made(drivers, driver); });
        return is_out ? PortRole::Out : PortRole::Supply;
    }
    // (two inverters that keep a bus)
    bool is_both = !decision.loop.empty() && decision.drivers.front().inputs.empty();
    for (const Driver& driver : decision.drivers) {
        if (decision.is_load) break;
        if (!is_both && role_of(drivers, net, driver) == PortRole::Out) {
            const bool can_let_go = !decision.is_static && decision.loop.empty();
            return can_let_go && is_taken_in(drivers, net) ? PortRole::Both : PortRole::Out;
        }
        is_both = true;
    }
    const std::vector<Stage::Pass>& passes = drivers.stages().of(net).passes;
    const bool meets_port = std::any_of(passes.begin(), passes.end(), [&](const Stage::Pass& p) {
        return drivers.flat().leads_outside(p.to);
    });
    if (is_both || meets_port) return PortRole::Both;
    if (drivers.ties().on(net).is_read || !passes.empty()) return PortRole::In;
    std::vector<Net> taps; // of a divider
    drivers.followers(net, taps);
    if (!taps.empty()) return PortRole::In;
    return is_well ? PortRole::Supply : PortRole::Both;
}

} // namespace

const std::vector<PortRole>& PortRoles::of(CellId id) {
    std::vector<PortRole>& roles = roles_[id];
    if (!roles.empty()) return roles;
    const CellTables& tables = blocks_.tables();
    const std::vector<PortNode> ports = ports_of(tables.circuit(), id);
    if (ports.empty()) return roles;
    Drivers drivers(blocks_, id);
    for (const PortNode& port : ports) {
        const NodeId node = port.node == kNoId ? kNoId : tables.net_of(id, port.node);
        if (node == kNoId || !tables[id].pins.has(node)) {
            roles.push_back(PortRole::Unused);
            continue;
        }
        const Uses uses = tables.uses_of(id, node);
        const bool is_well = uses.bodies[0] > 0 || uses.bodies[1] > 0;
        roles.push_back(role_of(drivers, drivers.flat().net(0, node), is_well));
    }
    return roles;
}

} // namespace spice::signal
