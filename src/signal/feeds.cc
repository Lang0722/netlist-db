#include "signal/feeds.h"

#include <algorithm>
#include <tuple>
#include <utility>

#include "signal/net_list.h"

namespace spice::signal {

using std::size_t;

namespace {

// The nets that one question looks at. Where they are not enough, nothing says that a net is not
// driven.
constexpr size_t kMostSearched = 200;

constexpr std::uint8_t kHigh = 1, kLow = 2; // the states of a loop, by its first net

// A pin that gives a state from inside: a bit on a bit line
bool is_state(const PinModel& pin) {
    return pin.is_fed && std::any_of(pin.inputs.begin(), pin.inputs.end(),
                                     [](const ModelInput& input) { return input.is_held; });
}

} // namespace

bool Feeds::gives(const Stage::Pass& pass, Net net, bool in_loop) {
    if (!pass.between.empty()) {
        // They meet at the tail of a differential pair, or at a shared foot of two gates: then the
        // other net has one half of its stage from there, and is an output as this one is.
        const Stage own = stages_.without(pass.to, pass.between, {});
        if (own.up != own.down) return false;
    }
    Reached first;
    first.net = pass.to;
    first.from = net;
    first.gates = pass.gates;
    first.by_load = is_load(net, pass.gates);
    for (const Gate& gate : pass.gates) {
        if (excludes(first.on, {gate})) return false;
        add_on({gate}, first.on);
    }
    return is_fed(std::move(first), in_loop, nullptr);
}

bool Feeds::gives_by_capacitor(Net from, Net net) {
    Reached first;
    first.net = from;
    first.from = net;
    first.by_capacitor = true;
    return is_fed(std::move(first), false, nullptr);
}

// Whether something drives a net, not counting what comes from the one before it, and along ways
// that can be on together. A net without a driver where nothing takes the signal on is an input:
// its driver is not in the netlist, or has another name. `outlets`: gets the states that may drive
// it, which the answer then leaves out
bool Feeds::is_fed(Reached first, bool in_loop, std::vector<Outlet>* outlets) {
    const Net without = first.from;
    std::vector<Net> seen = {without, first.net};
    std::vector<Reached> reached;
    reached.push_back(std::move(first));
    const auto add = [&](Reached next) {
        seen.push_back(next.net);
        reached.push_back(std::move(next));
    };
    bool is_used = false;
    for (size_t k = 0; k < reached.size() && k < kMostSearched; ++k) {
        const Reached at = std::move(reached[k]);
        if (flat().leads_outside(at.net)) return true;
        const Ties& ties = ties_.on(at.net);
        if (!ties.sources.empty() || !ties.unknown.empty()) return true;
        if (states_.has(at.net)) {
            const bool is_own = in_loop && is_in_loop(without, at.net);
            if (!is_own && is_held(at)) {
                Outlet outlet{at.net, at.from, at.gates};
                if (outlets != nullptr) {
                    outlets->push_back(std::move(outlet));
                } else if (drives_out(std::move(outlet))) {
                    return true;
                }
            }
            is_used = true; // it takes the signal in
            continue;
        }
        if (is_driven(at, in_loop)) return true;
        const size_t before = reached.size();
        Stage own;
        for (const Stage::Pass& pass : stage_from(at, own).passes) {
            if (in_loop && states_.has(pass.to)) continue;
            if (contains(seen, pass.to) || excludes(at.on, pass.gates)) continue;
            Reached next = at;
            next.net = pass.to;
            next.from = at.net;
            next.gates = pass.gates;
            next.by_load = at.by_load && is_load(at.net, pass.gates);
            add_on(pass.gates, next.on);
            add(std::move(next));
        }
        if (is_passed_on(at.net)) {
            is_used = true;
            continue;
        }
        for (const PinAt& far : ties.capacitors) {
            const Net to = flat().net_at(far);
            if (flat().supply(to) != 0 || contains(seen, to)) continue;
            add(Reached{to, at.net, {}, false, true, {}});
        }
        if (reached.size() == before) return true; // it ends here
    }
    return !is_used || reached.size() >= kMostSearched;
}

// Whether what a pass leads through is a load of `from`: a resistor, or a transistor with its gate
// there
bool Feeds::is_load(Net from, const std::vector<Gate>& gates) {
    return std::all_of(gates.begin(), gates.end(),
                       [&](const Gate& gate) { return gate.net == from; });
}

// The stage of a net as it is seen from the one before it. When that one is inside a stage, the
// ways around the net would lead back through it. `own`: where this is kept
const Stage& Feeds::stage_from(const Reached& at, Stage& own) {
    if (!stages_.is_inner(at.from)) return stages_.of(at.net);
    return own = stages_.without(at.net, {at.from}, {});
}

bool Feeds::is_passed_on(Net net) {
    const Ties& ties = ties_.on(net);
    return ties.is_read || !ties.blocks.empty();
}

bool Feeds::can_float(Net net) {
    const Ties& ties = ties_.on(net);
    const Stage& stage = stages_.of(net);
    return (stage.ways.empty() || !stage.up || !stage.down) &&
           std::all_of(ties.sources.begin(), ties.sources.end(),
                       [&](const PinAt& pin) {
                           return flat().table(pin.place).kinds[pin.line].does == Does::Feed;
                       }) &&
           std::all_of(ties.blocks.begin(), ties.blocks.end(), [&](const PinAt& pin) {
               const PinModel& own = ties_.pin_model(pin);
               return own.is_fed || own.is_load;
           });
}

// -------------------------------------------------------- transistors and blocks

// Whether a transistor to a supply, or a block, drives the net while the transistors on the way to
// it are on. A load at the end of other loads is none: the lower half of a divider. Nor are
// resistors behind a capacitor, which passes no constant on.
bool Feeds::is_driven(const Reached& at, bool in_loop) {
    Stage own;
    const Stage& stage = stage_from(at, own);
    const bool is_constant =
        (at.by_load && stage.is_load) || (at.by_capacitor && (stage.is_load || stage.ways.empty()));
    if ((stage.up || stage.down) && !is_constant) {
        std::vector<Gate> off;
        for (const Stage::Way& way : stage.ways) {
            for (const char type : {'n', 'p'}) {
                const Gate gate{way.gate.net, type, way.gate.at};
                if (way.has(type) && (is_keeper(way, at.net) || excludes(at.on, {gate}))) {
                    off.push_back(gate);
                }
            }
        }
        if (off.empty()) return true;
        std::vector<Net> closed;
        if (stages_.is_inner(at.from)) closed.push_back(at.from);
        const Stage rest = stages_.without(at.net, closed, off);
        if (rest.up || rest.down) return true;
    }
    const std::vector<PinAt>& blocks = ties_.on(at.net).blocks;
    return std::any_of(blocks.begin(), blocks.end(), [&](const PinAt& pin) {
        const PinModel& model = ties_.pin_model(pin);
        return !(in_loop && is_state(model)) &&
               !((at.by_load || at.by_capacitor) && model.is_load) && !is_off(pin, at.on);
    });
}

// Whether the transistors of a way only keep the level that the net has: they are on only while it
// has it, as with an inverter of the net at their gate, behind a multiplexer of N transistors.
bool Feeds::is_keeper(const Stage::Way& way, Net net) {
    if (way.ends != Stage::kPUp && way.ends != Stage::kNDown) return false;
    const bool is_up = way.ends == Stage::kPUp;
    const std::vector<Level>& levels = levels_.with(Level{way.gate.net, !is_up});
    return std::any_of(levels.begin(), levels.end(), [&](const Level& level) {
        return level.net == net && level.is_high == is_up;
    });
}

// Whether a block gives its pin nothing while the transistors of `on` are on
bool Feeds::is_off(const PinAt& pin, const LevelSet& on) {
    const auto is_without = [&](const std::vector<ModelGate>& needs) {
        return std::any_of(needs.begin(), needs.end(), [&](const ModelGate& need) {
            const PinAt at{pin.place, pin.line, need.node};
            return excludes(on, {Gate{flat().net_at(at), need.type, at}});
        });
    };
    const PinModel& own = ties_.pin_model(pin);
    return is_without(own.needs_up) && is_without(own.needs_down);
}

// ----------------------------------------------------------------- states

// Whether the state of a net is there while the transistors on the way to it are on. Many latches
// let go of it while they are open.
bool Feeds::is_held(const Reached& at) {
    if (is_driven(at, false)) return true;
    const std::vector<Stage::Pass>& passes = stages_.of(at.net).passes;
    return std::any_of(passes.begin(), passes.end(), [&](const Stage::Pass& pass) {
        return is_in_loop(pass.to, at.net) && !excludes(at.on, pass.gates);
    });
}

bool Feeds::Outlet::operator<(const Outlet& other) const {
    const auto key = [](const Gate& gate) { return std::tie(gate.net, gate.type); };
    if (state != other.state || to != other.to) {
        return std::tie(state, to) < std::tie(other.state, other.to);
    }
    return std::lexicographical_compare(
        gates.begin(), gates.end(), other.gates.begin(), other.gates.end(),
        [&](const Gate& a, const Gate& b) { return key(a) < key(b); });
}

// Whether a state can drive the net of `asked`. What can write it may be another state, and so on
// through a chain of registers, as far as one that something else writes. In a ring of them each is
// written by the one before it. So the answer is no only where it is no for all that are found.
bool Feeds::drives_out(Outlet asked) {
    struct Opened {
        Answer* answer = nullptr;
        std::vector<Outlet> writers; // those not looked at
    };
    std::vector<Opened> opened; // each of them writes the one before it
    bool is_found = false;
    const auto look_at = [&](Outlet outlet) {
        const auto [at, is_new] = outlets_.try_emplace(std::move(outlet), Answer::Open);
        if (!is_new) {
            is_found = at->second != Answer::No; // (an open one: a ring)
            return;
        }
        opened.push_back(Opened{&at->second, {}});
        is_found = drives_alone(at->first, opened.back().writers);
    };
    look_at(std::move(asked));
    while (!is_found && !opened.empty()) {
        Opened& last = opened.back();
        if (last.writers.empty()) {
            *last.answer = Answer::No;
            opened.pop_back();
            continue;
        }
        Outlet next = std::move(last.writers.back());
        last.writers.pop_back();
        look_at(std::move(next));
    }
    for (const Opened& one : opened) *one.answer = Answer::Yes;
    return is_found;
}

// The same without the other states that may write this one: `writers` gets them. A state does not
// drive a net that it comes in from: when nothing else can write it, and it goes out elsewhere.
// Transistors to the same net, or to the other side of the same latch, that are never on together
// with these are another way in: in a divider by two a latch writes one that writes it later.
bool Feeds::drives_alone(const Outlet& asked, std::vector<Outlet>& writers) {
    LevelSet on;
    add_on(asked.gates, on);
    const auto is_way_of_it = [&](const Stage::Pass& pass) {
        const bool is_to_it =
            pass.to == asked.to || (states_.has(asked.to) && is_in_loop(pass.to, asked.to));
        return is_to_it && !excludes(on, pass.gates);
    };
    bool goes_out = false;
    std::uint8_t written = 0;
    for (const StateTable::Member& member : states_.loop_of(asked.state)) {
        if (flat().leads_outside(member.net)) return true;
        for (const Stage::Pass& pass : stages_.of(member.net).passes) {
            if (is_in_loop(pass.to, asked.state) || is_way_of_it(pass)) continue;
            Reached next;
            next.net = pass.to;
            next.from = member.net;
            next.gates = pass.gates;
            next.by_load = is_load(member.net, pass.gates);
            add_on(pass.gates, next.on);
            if (is_fed(std::move(next), true, &writers)) return true;
            goes_out = true;
        }
        written |= written_by_gates(member);
        if (!goes_out) goes_out = is_read_outside(member.net);
    }
    return !goes_out || written == (kHigh | kLow);
}

bool Feeds::is_written_by_gates(Net net) {
    std::uint8_t written = 0;
    for (const StateTable::Member& member : states_.loop_of(net)) {
        written |= written_by_gates(member);
    }
    return written == (kHigh | kLow);
}

// The states that gates outside of the loop can write at one of its nets, whatever the loop holds
std::uint8_t Feeds::written_by_gates(const StateTable::Member& member) {
    const Stage& stage = stages_.of(member.net);
    std::vector<Gate> off;
    for (const Stage::Way& way : stage.ways) {
        if (!is_in_loop(way.gate.net, member.net)) continue;
        for (const char type : {'n', 'p'}) off.push_back(Gate{way.gate.net, type, way.gate.at});
    }
    const Stage rest = off.empty() ? stage : stages_.without(member.net, {}, off);
    bool up = rest.up, down = rest.down;
    for (const PinAt& pin : ties_.on(member.net).blocks) {
        const auto needs_loop = [&](const std::vector<ModelGate>& needs) {
            return std::any_of(needs.begin(), needs.end(), [&](const ModelGate& need) {
                const PinAt at{pin.place, pin.line, need.node};
                return is_in_loop(flat().net_at(at), member.net);
            });
        };
        const PinModel& own = ties_.pin_model(pin);
        if (!needs_loop(own.needs_up)) up = true;
        if (!needs_loop(own.needs_down)) down = true;
    }
    std::uint8_t written = 0;
    if (member.sense > 0 ? up : down) written |= kHigh;
    if (member.sense > 0 ? down : up) written |= kLow;
    return written;
}

// Whether a gate outside of the loop reads the net
bool Feeds::is_read_outside(Net net) {
    bool is_one = false;
    ties_.for_each_pin(net, [&](const PinAt& pin, const DeviceKind& kind, const BlockModel* model) {
        const auto leads_out = [&](std::uint32_t place) {
            return leads_outside_of(flat().net_at(PinAt{pin.place, pin.line, place}), net);
        };
        if (is_one) return;
        if (model == nullptr) {
            const bool is_end = pin.pin == kind.first || pin.pin == kind.second;
            const bool is_gate = pin.pin == kind.gate || (kind.does == Does::Join && !is_end);
            is_one = (kind.does == Does::Follow && !is_end) ||
                     (is_gate && (leads_out(kind.first) || leads_out(kind.second)));
            return;
        }
        is_one = model->pins[pin.pin].ends;
        for (NodeId other = 0; other < model->pins.size() && !is_one; ++other) {
            if (model->pins[other].follows_gate(pin.pin)) is_one = leads_out(other);
        }
    });
    return is_one;
}

// Whether `net`, or what is behind those inside of its stage, is a signal beside the loop of `loop`
bool Feeds::leads_outside_of(Net net, Net loop) {
    NetList nets;
    nets.add(net);
    for (size_t k = 0; k < nets.size(); ++k) {
        const Net at = nets[k];
        if (flat().supply(at) != 0 || is_in_loop(at, loop)) continue;
        if (!stages_.is_inner(at)) return true;
        for (const Link& link : ties_.on(at).links) nets.add(link.to);
    }
    return false;
}

// ------------------------------------------------------ transistors that are on

void Feeds::add_on(const std::vector<Gate>& gates, LevelSet& on) {
    for (const Gate& gate : gates) {
        if (gate.type != 0) on.add(levels_.with(gate));
    }
}

// Whether one of the gates is off at these levels. Also where an inverter or a decoder is between
// it and the nets that they are about
bool Feeds::excludes(const LevelSet& on, const std::vector<Gate>& gates) {
    return std::any_of(gates.begin(), gates.end(), [&](const Gate& gate) {
        if (gate.type == 0) return false;
        const std::vector<Level>& levels = levels_.with(gate);
        return std::any_of(levels.begin(), levels.end(), [&](const Level& level) {
            return on.has(Level{level.net, !level.is_high});
        });
    });
}

} // namespace spice::signal
