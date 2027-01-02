#include "signal/drivers.h"

#include <algorithm>
#include <cstddef>
#include <utility>

#include "signal/net_list.h"

namespace spice::signal {

using std::size_t;

namespace {

constexpr size_t kMostCapacitors = 1000; // nets that one follows through them
constexpr size_t kMostMoved = 5'000'000; // nets, from one net forward

} // namespace

void Drivers::add_source(Net net, const PinAt& pin, Decision& decision) {
    const CellTable& table = flat().table(pin.place);
    const DeviceKind& kind = table.kinds[pin.line];
    Driver driver;
    driver.at = pin;
    driver.through = Through::Source;
    if (kind.does == Does::Follow) {
        driver.through = Through::Follow;
        const size_t pins = device_at(flat().cell(pin.place), pin.line).nodes.size() +
                            table.read_count(pin.line);
        for (std::uint32_t k = 0; k < pins; ++k) {
            const PinAt at{pin.place, pin.line, k};
            const Net from = flat().net_at(at);
            if (k == pin.pin || from == net || flat().supply(from) != 0) continue;
            driver.inputs.push_back(Input{from, at, 0, false, false, k < 2});
        }
    }
    if (kind.does != Does::Feed) decision.is_static = true;
    decision.up = decision.down = true;
    decision.drivers.push_back(std::move(driver));
}

// The transistors to the supplies
void Drivers::add_stage(const Stage& stage, Decision& decision) {
    if (stage.up) decision.up = true;
    if (stage.down) decision.down = true;
    if (stage.is_static) decision.is_static = true;
    if (!stage.up && !stage.down) return;
    Driver driver;
    driver.at = stage.at;
    for (const Stage::Way& way : stage.ways) {
        Input input{way.gate.net, way.gate.at, 0, false, false, false};
        const bool is_down = (way.ends & (Stage::kNDown | Stage::kPUp)) != 0;
        const bool is_up = (way.ends & (Stage::kNUp | Stage::kPDown)) != 0;
        if (way.gate.type != 0 && is_down != is_up) {
            input.sense = static_cast<std::int8_t>(is_up ? 1 : -1);
        }
        input.is_strong = input.sense != 0 && (way.ends & (Stage::kNDown | Stage::kNUp)) != 0 &&
                          (way.ends & (Stage::kPDown | Stage::kPUp)) != 0;
        driver.inputs.push_back(input);
    }
    if (stage.ways.empty()) add_divided(stage, driver);
    decision.drivers.push_back(std::move(driver));
}

// Only resistors are between the net and its supplies. It follows those that transistors make.
void Drivers::add_divided(const Stage& stage, Driver& driver) {
    for (const Stage::Rail& rail : stage.rails) {
        const SupplyTable::Makers& makers = supplies_.of(rail.net);
        if (!makers.sources.empty() || flat().leads_outside(rail.net)) continue;
        const bool is_switched =
            std::any_of(makers.passes.begin(), makers.passes.end(),
                        [](const Stage::Pass& pass) { return !pass.gates.empty(); });
        if (is_switched) driver.inputs.push_back(Input{rail.net, rail.at, 1, false, false, true});
    }
}

void Drivers::add_block(const PinAt& pin, Decision& decision) {
    const BlockModel& model = ties_.model_of(pin);
    Driver driver;
    driver.through = Through::Block;
    driver.at = pin;
    for (const ModelInput& input : model.pins[pin.pin].inputs) {
        const PinAt at{pin.place, pin.line, input.node};
        const Net net = flat().net_at(at);
        if (flat().supply(net) != 0) continue;
        driver.inputs.push_back(
            Input{net, at, input.sense, input.is_strong, input.is_held, input.is_way});
    }
    // A supply of the cell that is no supply here: it is switched on and off
    for (const NodeId rail : model.rails) {
        const PinAt at{pin.place, pin.line, rail};
        const Net net = flat().net_at(at);
        if (flat().supply(net) == 0) driver.inputs.push_back(Input{net, at, 0, false, false, true});
    }
    decision.drivers.push_back(std::move(driver));
}

void Drivers::add_pass(Net net, const Stage::Pass& pass, Decision& decision) {
    Driver driver;
    driver.through = Through::Pass;
    driver.at = pass.at;
    driver.pass = &pass;
    driver.inputs.push_back(Input{pass.to, pass.far, 1, true, false, true});
    for (const Gate& gate : pass.gates) {
        const auto is_same = [&](const Input& input) { return input.net == gate.net; };
        if (gate.net == net || std::any_of(driver.inputs.begin(), driver.inputs.end(), is_same)) {
            continue;
        }
        driver.inputs.push_back(Input{gate.net, gate.at, 0, false, false, false});
    }
    decision.drivers.push_back(std::move(driver));
}

void Drivers::add_capacitors(Net net, Decision& decision) {
    NetList known;
    for (const Driver& driver : decision.drivers) {
        for (const Input& input : driver.inputs) known.add(input.net);
    }
    for (const PinAt& far : ties_.on(net).capacitors) {
        const Net from = flat().net_at(far);
        const size_t before = known.size();
        if (flat().supply(from) != 0 || before > kMostCapacitors || known.add(from) < before ||
            !feeds_.gives_by_capacitor(from, net)) {
            continue;
        }
        Driver driver;
        driver.through = Through::Capacitor;
        driver.at = far;
        driver.inputs.push_back(Input{from, far, 1, false, false, true});
        decision.drivers.push_back(std::move(driver));
    }
}

// `in_loop`: the net holds a state, and what can write it counts also where a gate drives it
Decision Drivers::decide_net(Net net, bool in_loop) {
    Decision decision;
    const Ties& ties = ties_.on(net);
    const Stage& stage = stages_.of(net);
    for (const PinAt& pin : ties.sources) add_source(net, pin, decision);
    const size_t sources = decision.is_static ? 0 : decision.drivers.size(); // of a current
    if (!stage.is_load) add_stage(stage, decision);
    for (const PinAt& pin : ties.blocks) {
        const PinModel& own = ties_.pin_model(pin);
        if (own.is_fed || own.is_load) continue;
        add_block(pin, decision);
        decision.up = decision.down = true;
        if (own.is_static) decision.is_static = true;
    }
    for (const PinAt& pin : ties.unknown) {
        Driver driver;
        driver.through = Through::Unknown;
        driver.at = pin;
        decision.drivers.push_back(std::move(driver));
    }
    if (!decision.is_static || in_loop) {
        const bool is_tap = stages_.is_tap(net); // (its divider decides it, and no switch)
        for (const Stage::Pass& pass : stage.passes) {
            if (is_tap && !pass.gates.empty()) continue;
            if (feeds_.gives(pass, net, in_loop)) add_pass(net, pass, decision);
        }
        for (const PinAt& pin : ties.blocks) {
            if (!in_loop && ties_.pin_model(pin).is_fed) add_block(pin, decision);
        }
    }
    const bool is_loaded = decision.drivers.size() == sources; // and nothing else is there
    if (!in_loop && feeds_.can_float(net)) add_capacitors(net, decision);
    if (is_loaded) {
        decision.is_load = decision.drivers.empty();
        if (stage.is_load) add_stage(stage, decision);
        for (const PinAt& pin : ties.blocks) {
            if (ties_.pin_model(pin).is_load) add_block(pin, decision);
        }
        if (decision.drivers.empty()) decision.is_load = false;
    }
    if (decision.drivers.empty() && !flat().leads_outside(net) && feeds_.is_passed_on(net)) {
        // Nothing drives it, but something takes a signal from it: it comes from one of the nets
        // that it meets. (Not from a state: that takes one in.)
        for (const Stage::Pass& pass : stage.passes) {
            if (!states_.has(pass.to)) add_pass(net, pass, decision);
        }
    }
    return decision;
}

int Drivers::sense_between(Net net, Net other) {
    if (net == other) return 1;
    if (!states_.has(net) || !states_.has(other) || !states_.is_one_loop(net, other)) return 0;
    for (const StateTable::Member& member : states_.loop_of(net)) {
        if (member.net == other) return member.sense;
    }
    return 0;
}

// For a net that holds a state: what decides the nets of its loop from outside of the loop
Decision Drivers::decide_loop(Net net) {
    Decision decision;
    decision.loop = {net};
    Driver state;
    bool has_pin = false, has_own = false; // where the state is made: at a gate of the net itself
    std::vector<Driver> others;
    const auto is_inside = [&](Net other) {
        return states_.has(other) && states_.is_one_loop(other, net);
    };
    const std::vector<StateTable::Member> members = states_.loop_of(net);
    int sense = 1; // of the net of the loop whose inputs come now, as `net` has it
    const auto add = [&](Input input) {
        if (is_inside(input.net)) {
            if (!contains(decision.loop, input.net)) decision.loop.push_back(input.net);
            return;
        }
        input.sense = static_cast<std::int8_t>(input.sense * sense);
        for (Input& known : state.inputs) {
            if (known.net != input.net) continue;
            if (known.sense != input.sense) known.sense = 0;
            if (flat().is_before(input.at, known.at)) known.at = input.at;
            return;
        }
        input.is_held = true;
        state.inputs.push_back(input);
    };
    const auto sense_of = [&](Net other) {
        for (const StateTable::Member& member : members) {
            if (member.net == other) return member.sense;
        }
        return 0;
    };
    bool has_way_in = false; // through transistors
    for (size_t k = 0; k < decision.loop.size(); ++k) {
        sense = sense_of(decision.loop[k]);
        const Decision own = decide_net(decision.loop[k], true);
        if (own.is_static) decision.is_static = true;
        if (k == 0) decision.up = own.up, decision.down = own.down;
        for (const Driver& driver : own.drivers) {
            if (driver.through == Through::Pass && !is_inside(driver.pass->to)) has_way_in = true;
            if (driver.through == Through::Source || driver.through == Through::Unknown) {
                others.push_back(driver);
                continue;
            }
            const bool is_own = k == 0 && driver.through != Through::Pass;
            if (!has_pin || (is_own && !has_own)) state.at = driver.at;
            has_pin = true;
            has_own = has_own || is_own;
            for (const Input& input : driver.inputs) add(input);
        }
        // What joins two nets of the loop is a part of it: its gates write the state or keep it.
        for (const Stage::Pass& pass : stages_.of(decision.loop[k]).passes) {
            if (!is_inside(pass.to)) continue;
            add(Input{pass.to, pass.far, 1, false, false, true});
            for (const Gate& gate : pass.gates) {
                add(Input{gate.net, gate.at, 0, false, false, false});
            }
        }
    }
    if (!has_way_in && !feeds_.is_written_by_gates(net)) {
        // What writes it has no driver in the netlist: the bit lines of a bit alone
        for (const Net member : std::vector<Net>(decision.loop)) {
            sense = sense_of(member);
            for (const Stage::Pass& pass : stages_.of(member).passes) {
                if (states_.has(pass.to)) continue;
                Decision open;
                add_pass(member, pass, open);
                for (const Input& input : open.drivers.front().inputs) add(input);
            }
        }
    }
    decision.drivers.push_back(std::move(state));
    for (Driver& other : others) decision.drivers.push_back(std::move(other));
    return decision;
}

// What makes the supply, and where there is only a way to others, those that come from elsewhere
Decision Drivers::decide_supply(Net net) {
    Decision decision;
    const SupplyTable::Makers& makers = supplies_.of(net);
    for (const PinAt& pin : makers.sources) {
        if (flat().table(pin.place).kinds[pin.line].does == Does::Cell) {
            add_block(pin, decision);
        } else {
            add_source(net, pin, decision);
        }
    }
    if (!makers.sources.empty()) return decision;
    for (const Stage::Pass& pass : makers.passes) {
        if (supplies_.is_made(pass.to, net)) add_pass(net, pass, decision);
    }
    if (!decision.drivers.empty()) return decision;
    for (const Stage::Pass& pass : makers.passes) add_pass(net, pass, decision);
    return decision;
}

const Decision& Drivers::decide(Net net) {
    if (const Decision* known = decisions_.find(net)) return *known;
    if (flat().supply(net) != 0) return decisions_.add(net, decide_supply(net));
    return decisions_.add(net, states_.has(net) ? decide_loop(net) : decide_net(net, false));
}

// --------------------------------------------------------------- the other way

// The pins that a line or a block moves when `net` moves
void Drivers::moved_pins(Net net, std::vector<PinAt>& pins) {
    ties_.for_each_pin(net, [&](const PinAt& pin, const DeviceKind& kind, const BlockModel* model) {
        const auto at_place = [&pin](NodeId place) { return PinAt{pin.place, pin.line, place}; };
        if (model != nullptr) {
            // (a supply of the cell that is switched: what the cell drives follows it)
            const bool is_rail = std::find(model->rails.begin(), model->rails.end(), pin.pin) !=
                                 model->rails.end();
            const auto is_this = [&](const auto& x) { return x.node == pin.pin; };
            for (NodeId other = 0; other < model->pins.size(); ++other) {
                const PinModel& m = model->pins[other];
                if (other == pin.pin) continue;
                if ((is_rail && m.drives) ||
                    std::any_of(m.inputs.begin(), m.inputs.end(), is_this) ||
                    std::any_of(m.joins.begin(), m.joins.end(), [&](const ModelJoin& join) {
                        return join.to == pin.pin ||
                               std::any_of(join.gates.begin(), join.gates.end(), is_this);
                    })) {
                    pins.push_back(at_place(other));
                }
            }
            return;
        }
        const bool is_end = pin.pin == kind.first || pin.pin == kind.second;
        // (or what the value of a resistor reads)
        const bool is_gate = pin.pin == kind.gate || (kind.does == Does::Join && !is_end);
        switch (kind.does) {
        case Does::Switch:
        case Does::Join:
        case Does::Clamp:
        case Does::Hold:
        case Does::Couple:
            if (is_gate || pin.pin == kind.second) pins.push_back(at_place(kind.first));
            if (is_gate || pin.pin == kind.first) pins.push_back(at_place(kind.second));
            return;
        case Does::Follow:
            if (is_end) return;
            pins.push_back(at_place(0));
            pins.push_back(at_place(1));
            return;
        default: return;
        }
    });
}

void Drivers::followers(Net net, std::vector<Net>& found) {
    found.clear();
    std::vector<PinAt> pins;
    moved_pins(net, pins);
    NetList ends; // those nets, and behind those inside a stage the next ones
    const auto add = [&](Net end) {
        if (end != net && flat().node(end) != kGround) ends.add(end);
    };
    for (const PinAt& pin : pins) add(flat().net_at(pin));
    for (size_t k = 0; k < ends.size() && k < kMostMoved; ++k) {
        const Net end = ends[k];
        if (stages_.is_inner(end)) {
            for (const Link& link : ties_.on(end).links) {
                if (flat().supply(link.to) == 0) add(link.to);
            }
            continue;
        }
        if (stages_.is_tap(end)) { // (so can the others of its divider)
            for (const Link& link : ties_.on(end).links) {
                if (link.type == '-' && flat().supply(link.to) == 0) add(link.to);
            }
        }
        const Decision& decision = decide(end);
        const bool follows = std::any_of(
            decision.drivers.begin(), decision.drivers.end(), [&](const Driver& driver) {
                return std::any_of(driver.inputs.begin(), driver.inputs.end(),
                                   [&](const Input& input) { return input.net == net; });
            });
        if (follows) found.push_back(end);
    }
    std::sort(found.begin(), found.end(),
              [&](Net a, Net b) { return flat().is_before(a, b); });
}

} // namespace spice::signal
