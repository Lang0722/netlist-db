#include "signal/trace.h"

#include <algorithm>
#include <deque>
#include <unordered_map>
#include <unordered_set>

#include "signal/net_list.h"

namespace spice::signal {

using std::size_t;

namespace {

// Resistors and sources between two nets are no gate: one signal is on both.
bool is_wire(const Driver& driver) {
    return driver.through == Through::Pass && driver.pass->gates.empty();
}

// (a resistor to a supply, which is only a load where something else drives the net)
bool gives_nothing(const Driver& driver) {
    return driver.inputs.empty() && driver.through != Through::Source &&
           driver.through != Through::Unknown;
}

const Input* input_of(const Driver& driver, Net net) {
    for (const Input& input : driver.inputs) {
        if (input.net == net) return &input;
    }
    return nullptr;
}

struct PinHash {
    size_t operator()(const PinAt& pin) const {
        const std::uint64_t place = std::uint64_t{pin.place} << 32 | pin.line;
        return static_cast<size_t>((place * 31 + pin.pin) * 0x9e3779b97f4a7c15ULL);
    }
};

class Walk {
  public:
    Walk(Drivers& drivers, const SignalOptions& options)
        : drivers_(drivers), flat_(drivers.flat()), options_(options) {}

    SignalTrace run(Net start) {
        starts_.insert(start);
        reach(start, 0, false);
        if (options_.is_forward) {
            // What holds a state together is one register, and each of its nets can lead on.
            for (const Net same : drivers_.decide(start).loop) {
                starts_.insert(same);
                first_latch_.insert(same);
                reach(same, 0, false);
            }
        }
        while (!queue_.empty()) {
            const Reached at = queue_.front();
            queue_.pop_front();
            if (done_.size() <= at.net) done_.resize(at.net + at.net / 2 + 16, false);
            if (done_[at.net]) continue; // (a shorter way to it was there first)
            done_[at.net] = true;
            if (at.steps == options_.depth) {
                end(SignalEnd::Kind::Depth, at.net);
            } else if (options_.is_forward) {
                forward(at);
            } else {
                back(at);
            }
            if (made_.steps.size() > options_.most_steps || drivers_.ties().is_cut()) {
                made_.is_cut = true;
                break;
            }
        }
        return std::move(made_);
    }

  private:
    struct Reached {
        Net net = 0;
        std::uint32_t steps = 0;
    };

    // `is_same_signal`: it is no step further than the net before it.
    void reach(Net net, std::uint32_t steps, bool is_same_signal) {
        const auto [known, is_new] = seen_.try_emplace(net, steps);
        if (!is_new && known->second <= steps) return;
        known->second = steps;
        if (is_same_signal) {
            queue_.push_front(Reached{net, steps});
        } else {
            queue_.push_back(Reached{net, steps});
        }
    }

    void end(SignalEnd::Kind kind, Net net) {
        SignalEnd made;
        made.kind = kind;
        made.net = net;
        made_.ends.push_back(made);
    }
    void end(SignalEnd::Kind kind, Net net, const PinAt& pin) {
        if (!end_pins_.insert(pin).second) return;
        SignalEnd made;
        made.kind = kind;
        made.net = net;
        made.pin = pin;
        made.has_pin = true;
        made_.ends.push_back(made);
    }

    void use_supplies(const Net net) {
        for (const Stage::Rail& rail : drivers_.stages().of(net).rails) {
            if (known_supplies_.insert(rail.net).second) made_.supplies.push_back(rail.net);
        }
    }

    // Whether the trace goes through the register whose output (back) or input (forward) is `net`:
    // the one where it starts. `is_way`: a transmission gate leads to the next state, which is the
    // other latch of the same flip-flop.
    bool goes_through(Net net, bool is_way) const {
        return options_.through_registers || is_start(net) ||
               (is_way && first_latch_.count(net) != 0);
    }
    bool is_start(Net net) const { return starts_.count(net) != 0; }

    void back(const Reached& at) {
        const Decision& decision = drivers_.decide(at.net);
        if (flat_.leads_outside(at.net)) { // (a gate of its own drives an output)
            if (!decision.is_static) end(SignalEnd::Kind::Outside, at.net);
        } else if (decision.drivers.empty()) {
            end(SignalEnd::Kind::Undriven, at.net);
        }
        if (flat_.supply(at.net) == 0) use_supplies(at.net);
        // (the nets of a loop are one register)
        for (const Net same : decision.loop) seen_[same] = 0;
        const bool is_passed = goes_through(at.net, true);
        if (std::all_of(decision.drivers.begin(), decision.drivers.end(), gives_nothing) &&
            !decision.drivers.empty()) {
            // Only resistors to supplies are on it; or it is a state that nothing writes, as in a
            // bit without its bit lines.
            end(decision.loop.empty() ? SignalEnd::Kind::Constant : SignalEnd::Kind::Register,
                at.net);
        }
        for (const Driver& driver : decision.drivers) {
            SignalStep step;
            step.step = at.steps + 1;
            step.net = at.net;
            step.driver = &driver;
            if (driver.through == Through::Source) {
                end(SignalEnd::Kind::Source, at.net, driver.at);
            } else if (driver.through == Through::Unknown) {
                end(SignalEnd::Kind::Unknown, at.net, driver.at);
            }
            for (const Input& input : driver.inputs) {
                if (input.is_held) step.is_register = true;
                if (input.is_held && !is_passed) continue;
                if (is_start(at.net) && input.is_held && input.is_way) {
                    first_latch_.insert(input.net);
                }
                const bool is_same = is_wire(driver);
                reach(input.net, at.steps + (is_same ? 0 : 1), is_same);
            }
            if (step.is_register && !is_passed) {
                end(SignalEnd::Kind::Register, at.net, driver.at);
            }
            made_.steps.push_back(step);
        }
    }

    void forward(const Reached& at) {
        std::vector<Net> nets;
        drivers_.followers(at.net, nets);
        const Ties& ties = drivers_.ties().on(at.net);
        const Decision& own = drivers_.decide(at.net);
        if (flat_.leads_outside(at.net) && !own.drivers.empty()) { // (into an input it comes)
            end(SignalEnd::Kind::Outside, at.net);
        } else if (nets.empty() && ties.ends.empty() && ties.unknown.empty() &&
                   !leads_on(own.loop, at.net)) {
            end(SignalEnd::Kind::Unread, at.net);
        }
        for (const PinAt& pin : ties.ends) end(SignalEnd::Kind::Inside, at.net, pin);
        for (const PinAt& pin : ties.unknown) end(SignalEnd::Kind::Unknown, at.net, pin);
        for (const Net net : nets) {
            const Decision& decision = drivers_.decide(net);
            if (done_.size() > net && done_[net]) continue;
            if (flat_.supply(net) != 0) {
                if (made_supplies_.insert(net).second) end(SignalEnd::Kind::Supply, net);
                continue;
            }
            use_supplies(net);
            bool is_new = false;
            for (const Driver& driver : decision.drivers) {
                const Input* input = input_of(driver, at.net);
                if (input == nullptr) continue;
                SignalStep step;
                step.step = at.steps + 1;
                step.net = net;
                step.driver = &driver;
                step.is_register = input->is_held;
                step.from = at.net;
                if (input->is_held && !goes_through(at.net, input->is_way)) {
                    if (!registers_.insert(net).second) continue;
                    for (const Net same : decision.loop) registers_.insert(same);
                    end(SignalEnd::Kind::Register, net, input->at);
                    made_.steps.push_back(step);
                    continue;
                }
                is_new = is_new || seen_.count(net) == 0;
                const bool is_same = is_wire(driver);
                reach(net, at.steps + (is_same ? 0 : 1), is_same);
                if (is_new) made_.steps.push_back(step);
            }
            if (!is_new) continue;
            for (const Net same : decision.loop) {
                reach(same, at.steps + 1, false);
                if (is_start(at.net)) first_latch_.insert(same);
            }
        }
    }

    // Whether another net of the register `loop` says how the signal goes on, or that it does not
    bool leads_on(const std::vector<Net>& loop, Net net) {
        std::vector<Net> nets;
        return std::any_of(loop.begin(), loop.end(), [&](Net same) {
            drivers_.followers(same, nets);
            return !nets.empty() || same < net;
        });
    }

    Drivers& drivers_;
    Flat& flat_;
    const SignalOptions options_;
    SignalTrace made_;
    std::unordered_set<Net> starts_;      // where the trace starts: a net, or those of a register
    std::unordered_set<Net> first_latch_; // the nets of the latch next to that
    std::deque<Reached> queue_;
    std::unordered_map<Net, std::uint32_t> seen_; // with the steps to it
    std::vector<bool> done_;
    std::unordered_set<Net> registers_; // forward: the outputs of those where it stopped
    std::unordered_set<PinAt, PinHash> end_pins_;
    std::unordered_set<Net> known_supplies_;
    std::unordered_set<Net> made_supplies_; // forward: those that are an end
};

} // namespace

SignalTrace trace_signal(Drivers& drivers, Net start, const SignalOptions& options) {
    return Walk(drivers, options).run(start);
}

// Back from `to`: a net follows few others, and a clock has a thousand followers.
bool find_way(Drivers& drivers, Net from, Net to, const SignalOptions& options,
              SignalTrace& found) {
    struct Before {
        Net net = 0; // that follows this one
        const Driver* driver = nullptr;
        std::uint32_t steps = 0;
    };
    std::vector<Net> starts = drivers.decide(from).loop; // (itself first)
    if (starts.empty() || contains(starts, to)) starts = {from};
    for (const bool through_registers : {false, true}) {
        if (from == to || (through_registers && !found.steps.empty())) break;
        std::unordered_map<Net, Before> known;
        std::deque<Net> queue = {to};
        known[to] = Before{};
        const auto nearest = [&] { // of the starts that were reached
            auto best = known.end();
            for (const Net start : starts) {
                const auto at = known.find(start);
                if (at == known.end()) continue;
                if (best == known.end() || at->second.steps < best->second.steps) best = at;
            }
            return best;
        };
        while (!queue.empty()) {
            const Net net = queue.front();
            queue.pop_front();
            const std::uint32_t steps = known[net].steps;
            // (one through a resistor can be shorter than the way that is there)
            const auto way = nearest();
            if (way != known.end() && way->second.steps <= steps) break;
            if (steps >= options.depth) continue;
            const Decision& decision = drivers.decide(net);
            for (const Driver& driver : decision.drivers) {
                for (const Input& input : driver.inputs) {
                    if (input.is_held && !through_registers) continue;
                    const bool is_same = is_wire(driver);
                    const Before before{net, &driver, steps + (is_same ? 0 : 1)};
                    const auto [at, is_new] = known.try_emplace(input.net, before);
                    if (!is_new && at->second.steps <= before.steps) continue;
                    at->second = before;
                    if (is_same) {
                        queue.push_front(input.net);
                    } else {
                        queue.push_back(input.net);
                    }
                }
            }
            if (known.size() > options.most_steps || drivers.ties().is_cut()) {
                found.is_cut = true;
                break;
            }
        }
        const auto start = nearest();
        if (start == known.end()) continue;
        std::uint32_t steps = 0;
        for (Net net = start->first; net != to;) {
            const Before& before = known[net];
            SignalStep step;
            if (!is_wire(*before.driver) || steps == 0) ++steps;
            step.step = steps;
            step.net = before.net;
            step.driver = before.driver;
            step.from = net;
            step.is_register = input_of(*before.driver, net)->is_held;
            found.steps.push_back(step);
            net = before.net;
        }
        return true;
    }
    return false;
}

} // namespace spice::signal
