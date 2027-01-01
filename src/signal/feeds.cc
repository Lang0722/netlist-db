#include "signal/feeds.h"

#include <algorithm>
#include <utility>

#include "signal/net_list.h"

namespace spice::signal {

using std::size_t;

namespace {

// The nets that one question looks at. Where they are not enough, nothing says that a net is not
// driven.
constexpr size_t kMostSearched = 200;
constexpr size_t kMostCopies = 4; // a gate and those before it, each behind an inverter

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
    searched_ = 0;
    return is_fed(pass.to, net, pass.gates, in_loop);
}

// Whether something drives `net`, not counting what comes from `without`, and along ways that can be
// on together with the transistors of `gates`
bool Feeds::is_fed(Net net, Net without, const std::vector<Gate>& gates, bool in_loop) {
    struct Reached {
        Net net = 0;
        Net from = 0;
        std::vector<Gate> on;
    };
    std::vector<Reached> reached = {Reached{net, without, gates}};
    std::vector<Net> seen = {without, net};
    for (size_t k = 0; k < reached.size(); ++k) {
        if (++searched_ > kMostSearched) return true;
        const Reached at = std::move(reached[k]);
        if (flat().leads_outside(at.net)) return true;
        const bool has_state = states_.has(at.net);
        if (in_loop && has_state && is_in_loop(without, at.net)) continue;
        const Ties& ties = ties_.on(at.net);
        if (!ties.sources.empty() || !ties.unknown.empty()) return true;
        if (has_state) {
            if (is_held(at.net, at.on) && drives_out(at.net, at.from)) return true;
            continue;
        }
        if (is_driven(at.net, at.on, in_loop)) return true;
        for (const Stage::Pass& pass : stages_.of(at.net).passes) {
            if (contains(seen, pass.to) || excludes(at.on, pass.gates)) continue;
            seen.push_back(pass.to);
            if (in_loop && states_.has(pass.to)) continue;
            Reached next{pass.to, at.net, at.on};
            next.on.insert(next.on.end(), pass.gates.begin(), pass.gates.end());
            reached.push_back(std::move(next));
        }
    }
    return false;
}

// -------------------------------------------------------- transistors and blocks

// Whether a transistor to a supply, or a block, drives the net while the transistors of `on` are on
bool Feeds::is_driven(Net net, const std::vector<Gate>& on, bool in_loop) {
    const Stage& stage = stages_.of(net);
    if (stage.up || stage.down) {
        std::vector<Gate> off;
        for (const Stage::Way& way : stage.ways) {
            for (const char type : {'n', 'p'}) {
                const Gate gate{way.gate.net, type, way.gate.at};
                if (way.has(type) && (is_keeper(way, net) || excludes(on, {gate}))) {
                    off.push_back(gate);
                }
            }
        }
        if (off.empty()) return true;
        const Stage rest = stages_.without(net, {}, off);
        if (rest.up || rest.down) return true;
    }
    const std::vector<PinAt>& blocks = ties_.on(net).blocks;
    return std::any_of(blocks.begin(), blocks.end(), [&](const PinAt& pin) {
        return !(in_loop && is_state(ties_.pin_model(pin))) && !is_off(pin, on);
    });
}

// Whether the transistors of a way only keep the level that the net has: an inverter on the net is
// at their gate, as behind a multiplexer of N transistors.
bool Feeds::is_keeper(const Stage::Way& way, Net net) {
    if (way.ends != Stage::kPUp && way.ends != Stage::kNDown) return false;
    const Copy from = followed(way.gate.net);
    return from.sense < 0 && from.net == net;
}

// Whether a block gives its pin nothing while the transistors of `on` are on
bool Feeds::is_off(const PinAt& pin, const std::vector<Gate>& on) {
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

// Whether the state at `at` is there while the transistors of `on` are on. Many latches let go of it
// while they are open.
bool Feeds::is_held(Net at, const std::vector<Gate>& on) {
    if (is_driven(at, on, false)) return true;
    const std::vector<Stage::Pass>& passes = stages_.of(at).passes;
    return std::any_of(passes.begin(), passes.end(), [&](const Stage::Pass& pass) {
        return is_in_loop(pass.to, at) && !excludes(on, pass.gates);
    });
}

// Whether the state that `at` holds can drive `to`, a net beside its loop. Not where the state comes
// in from there: when nothing else can write it, and it goes out elsewhere.
bool Feeds::drives_out(Net at, Net to) {
    bool goes_out = false;
    std::uint8_t written = 0;
    for (const StateTable::Member& member : states_.loop_of(at)) {
        if (flat().leads_outside(member.net)) return true;
        for (const Stage::Pass& pass : stages_.of(member.net).passes) {
            const bool is_this =
                pass.to == to || (states_.has(to) && is_in_loop(pass.to, to));
            if (is_this || is_in_loop(pass.to, at)) continue;
            if (is_fed(pass.to, member.net, pass.gates, true)) return true;
            goes_out = true;
        }
        written |= written_by_gates(member);
        if (!goes_out) goes_out = is_read_outside(member.net);
    }
    return !goes_out || written == (kHigh | kLow);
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
            const bool is_gate =
                pin.pin == kind.gate || (kind.does == Does::Join && !is_end);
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

// -------------------------------------------------------- gates that go together

// Two ways that are never on together: also where an inverter is between the gate of one and that of
// the other.
bool Feeds::excludes(const std::vector<Gate>& a, const std::vector<Gate>& b) {
    for (const Gate& x : a) {
        for (const Gate& y : b) {
            if (x.type == 0 || y.type == 0) continue;
            for (const Copy& p : copies_of(x.net)) {
                for (const Copy& q : copies_of(y.net)) {
                    if (p.net == q.net && (x.type == y.type) != (p.sense == q.sense)) return true;
                }
            }
        }
    }
    return false;
}

// The net behind which `net` is the output of an inverter or a buffer
Feeds::Copy Feeds::followed(Net net) {
    if (flat().supply(net) != 0 || flat().leads_outside(net)) return Copy{};
    const Ties& ties = ties_.on(net);
    if (!ties.sources.empty() || !ties.unknown.empty()) return Copy{};
    const Stage& stage = stages_.of(net);
    Copy found;
    if (stage.up || stage.down) {
        const bool is_inverter = stage.is_static && stage.ways.size() == 1 &&
                                 stage.ways[0].ends == (Stage::kNDown | Stage::kPUp);
        if (!is_inverter) return Copy{};
        found = Copy{stage.ways[0].gate.net, -1};
    }
    for (const PinAt& pin : ties.blocks) { // (more than one: they are parallel)
        const PinModel& own = ties_.pin_model(pin);
        if (!own.is_static || own.inputs.size() != 1) return Copy{};
        const ModelInput& input = own.inputs.front();
        if (!input.is_strong || input.is_held || input.sense == 0) return Copy{};
        const Copy one{flat().net_at(PinAt{pin.place, pin.line, input.node}), input.sense};
        const bool is_other = found.net != one.net || found.sense != one.sense;
        if (flat().supply(one.net) != 0 || (found.sense != 0 && is_other)) return Copy{};
        found = one;
    }
    return found;
}

// The net itself, then those it follows through inverters and buffers alone
const std::vector<Feeds::Copy>& Feeds::copies_of(Net net) {
    if (const std::vector<Copy>* known = copies_.find(net)) return *known;
    std::vector<Copy> copies = {Copy{net, 1}};
    while (copies.size() < kMostCopies) {
        const Copy& last = copies.back();
        const Copy from = followed(last.net);
        if (from.sense == 0) break;
        copies.push_back(Copy{from.net, from.sense * last.sense});
    }
    return copies_.add(net, std::move(copies));
}

} // namespace spice::signal
