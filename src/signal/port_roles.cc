#include "signal/port_roles.h"

#include <algorithm>
#include <cstddef>

#include "elab/circuit_names.h"
#include "signal/drivers.h"

namespace spice::signal {

namespace {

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
        if (!is_both && role_of(drivers, net, driver) == PortRole::Out) return PortRole::Out;
        is_both = true;
    }
    const std::vector<Stage::Pass>& passes = drivers.stages().of(net).passes;
    const bool meets_port = std::any_of(passes.begin(), passes.end(), [&](const Stage::Pass& p) {
        return drivers.flat().leads_outside(p.to);
    });
    if (is_both || meets_port) return PortRole::Both;
    if (drivers.ties().on(net).is_read || !passes.empty()) return PortRole::In;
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
