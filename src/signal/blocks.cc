#include "signal/blocks.h"

#include <algorithm>
#include <unordered_map>

#include "signal/drivers.h"

namespace spice::signal {

using std::size_t;

namespace {

constexpr Count kMostTransistors = 200; // of a cell that is one step
constexpr size_t kMostInRow = 4;        // transmission gates between a pin and what drives it

// What a pin of a cell follows, found from the nets in the cell
class PinReader {
  public:
    PinReader(Drivers& drivers, NodeId pin, BlockModel& model)
        : drivers_(drivers), flat_(drivers.flat()), pin_(pin), model_(model) {}

    PinModel read() {
        const Net net = flat_.net(0, pin_);
        seen_.push_back(net);
        gather(net, ModelJoin{});
        follow();
        made_.drives = is_driven_ || made_.is_fed;
        if (made_.drives) read_needs(net, 0);
        if (is_driven_) made_.is_fed = false;
        made_.is_static = is_driven_ && drivers_.decide(net).is_static;
        made_.is_load = is_driven_ && drivers_.decide(net).is_load;
        for (const auto& [node, input] : inputs_) made_.inputs.push_back(input);
        std::sort(made_.inputs.begin(), made_.inputs.end(),
                  [](const ModelInput& a, const ModelInput& b) { return a.node < b.node; });
        return std::move(made_);
    }

  private:
    // How a net is between the pin and its inputs
    struct Mark {
        std::int8_t sense = 1;
        bool is_strong = true;
        bool is_held = false;
        bool is_way = true;
        bool operator==(const Mark& o) const {
            return sense == o.sense && is_strong == o.is_strong && is_held == o.is_held &&
                   is_way == o.is_way;
        }
    };
    struct Step {
        Net net;
        Mark mark;
    };

    static Mark after(const Mark& mark, const Input& input) {
        return Mark{static_cast<std::int8_t>(mark.sense * input.sense),
                    mark.is_strong && input.is_strong, mark.is_held || input.is_held,
                    mark.is_way && input.is_way};
    }
    static Mark both(const Mark& a, const Mark& b) {
        return Mark{a.sense == b.sense ? a.sense : std::int8_t{0}, a.is_strong || b.is_strong,
                    a.is_held && b.is_held, a.is_way && b.is_way};
    }

    bool is_pass(const Driver& driver) const { return driver.through == Through::Pass; }

    // Something in the cell drives the net, and not only what is outside
    bool is_fed_inside(Net net, std::vector<Net>& on_way) {
        if (flat_.leads_outside(net)) return false;
        if (std::find(on_way.begin(), on_way.end(), net) != on_way.end()) return false;
        on_way.push_back(net);
        const Decision& decision = drivers_.decide(net);
        if (!decision.loop.empty()) return true;
        for (const Driver& driver : decision.drivers) {
            if (!is_pass(driver) || is_fed_inside(driver.inputs[0].net, on_way)) return true;
        }
        return false;
    }

    // From the pin through transistors that are on: to the other pins, which it joins, and to
    // nets inside that something drives. `way`: what is between the pin and the net
    void gather(Net net, const ModelJoin& way) {
        const Decision& decision = drivers_.decide(net);
        if (!decision.loop.empty()) model_.has_state = true;
        for (const Driver& driver : decision.drivers) {
            if (!is_pass(driver) || !decision.loop.empty()) {
                (net == seen_.front() ? is_driven_ : made_.is_fed) = true;
                add(driver, Mark{});
                continue;
            }
            const Net to = driver.pass->to;
            if (to == seen_.front()) continue;
            std::vector<Net> on_way;
            if (is_fed_inside(to, on_way)) {
                made_.is_fed = true;
                add(driver, Mark{});
                continue;
            }
            ModelJoin longer = way;
            longer.type = both_types(way.type, driver.pass->type);
            for (const Gate& gate : driver.pass->gates) add_pins(gate, longer.gates);
            if (flat_.leads_outside(to)) {
                longer.to = flat_.node(to);
                join(longer);
            } else if (std::find(seen_.begin(), seen_.end(), to) == seen_.end()) {
                seen_.push_back(to);
                gather(to, longer);
            }
        }
    }

    // The pins that decide the gate of a transistor: the one on it, or those behind the inverter or
    // the decoder of a select signal
    void add_pins(const Gate& gate, std::vector<ModelGate>& gates) {
        const auto add = [&](const ModelGate& made) {
            if (!has(gates, made)) gates.push_back(made);
        };
        if (flat_.leads_outside(gate.net)) {
            add(ModelGate{flat_.node(gate.net), gate.type});
            return;
        }
        std::vector<ModelGate> needed;
        if (gate.type != 0) add_needed(Level{gate.net, gate.type == 'n'}, needed);
        for (const ModelGate& made : needed) add(made);
        PinReader reader(drivers_, pin_, model_);
        reader.queue_.push_back(Step{gate.net, Mark{}});
        reader.follow();
        for (const auto& [node, input] : reader.inputs_) {
            const NodeId read = input.node; // (a lambda of C++17 cannot use a name of the pair)
            const auto is_same = [&](const ModelGate& made) { return made.node == read; };
            if (std::none_of(needed.begin(), needed.end(), is_same)) add(ModelGate{node, 0});
        }
    }

    // The pins that have to be high, or low, for a level in the cell
    void add_needed(const Level& level, std::vector<ModelGate>& gates) {
        for (const Level& at : drivers_.levels().with(level)) {
            if (!flat_.leads_outside(at.net)) continue;
            const ModelGate made{flat_.node(at.net), at.is_high ? 'n' : 'p'};
            if (!has(gates, made)) gates.push_back(made);
        }
    }

    // The gates without which nothing takes the net up, and those without which nothing takes it
    // down
    void read_needs(Net net, size_t passes) {
        const Decision& decision = drivers_.decide(net);
        if (decision.drivers.size() != 1 || !decision.loop.empty() || passes > kMostInRow) return;
        const Driver& driver = decision.drivers.front();
        if (is_pass(driver)) {
            for (const Gate& gate : driver.pass->gates) {
                if (gate.type == 0) continue;
                add_needed(Level{gate.net, gate.type == 'n'}, made_.needs_up);
                add_needed(Level{gate.net, gate.type == 'n'}, made_.needs_down);
            }
            read_needs(driver.pass->to, passes + 1);
            return;
        }
        if (driver.through != Through::Gates && driver.through != Through::Block) return;
        LevelTable& levels = drivers_.levels();
        for (const Level& level : levels.needed(net, true)) add_needed(level, made_.needs_up);
        for (const Level& level : levels.needed(net, false)) add_needed(level, made_.needs_down);
    }

    static bool has(const std::vector<ModelGate>& gates, const ModelGate& gate) {
        return std::any_of(gates.begin(), gates.end(), [&](const ModelGate& known) {
            return known.node == gate.node && known.type == gate.type;
        });
    }

    void join(ModelJoin made) {
        const auto is_same = [&](const ModelJoin& known) { return known.to == made.to; };
        if (std::any_of(made_.joins.begin(), made_.joins.end(), is_same)) return;
        std::sort(made.gates.begin(), made.gates.end(),
                  [](const ModelGate& a, const ModelGate& b) { return a.node < b.node; });
        made_.joins.push_back(std::move(made));
    }

    void add(const Driver& driver, const Mark& mark) {
        for (const Input& input : driver.inputs) reach(input.net, after(mark, input));
    }

    void reach(Net net, Mark mark) {
        if (flat_.leads_outside(net)) {
            const NodeId node = flat_.node(net);
            if (node == pin_) return;
            const ModelInput made{node, mark.sense, mark.is_strong, mark.is_held, mark.is_way};
            const auto [known, is_new] = inputs_.try_emplace(node, made);
            if (is_new) return;
            ModelInput& input = known->second;
            mark = both(mark, Mark{input.sense, input.is_strong, input.is_held, input.is_way});
            input = ModelInput{node, mark.sense, mark.is_strong, mark.is_held, mark.is_way};
            return;
        }
        const auto [known, is_new] = marks_.try_emplace(net, mark);
        if (!is_new) {
            mark = both(mark, known->second);
            if (mark == known->second) return;
            known->second = mark;
        }
        queue_.push_back(Step{net, mark});
    }

    // Back from the nets reached to the pins of the cell
    void follow() {
        for (size_t k = 0; k < queue_.size(); ++k) {
            const Step step = queue_[k];
            const Decision& decision = drivers_.decide(step.net);
            if (!decision.loop.empty()) model_.has_state = true;
            for (const Driver& driver : decision.drivers) add(driver, step.mark);
        }
        queue_.clear();
    }

    Drivers& drivers_;
    Flat& flat_;
    const NodeId pin_;
    BlockModel& model_;
    PinModel made_;
    bool is_driven_ = false;
    std::vector<Net> seen_;
    std::vector<Step> queue_;
    std::unordered_map<Net, Mark> marks_;
    std::unordered_map<NodeId, ModelInput> inputs_;
};

// Whether transistors of the cell lead from another supply to this one
bool makes_supply(Drivers& drivers, NodeId node) {
    const Decision& decision = drivers.decide(drivers.flat().net(0, node));
    return std::any_of(decision.drivers.begin(), decision.drivers.end(), [](const Driver& driver) {
        return driver.through == Through::Pass && !driver.pass->gates.empty();
    });
}

} // namespace

bool PinModel::follows_gate(NodeId node) const {
    return std::any_of(
               inputs.begin(), inputs.end(),
               [&](const ModelInput& input) { return input.node == node && !input.is_way; }) ||
           std::any_of(joins.begin(), joins.end(), [&](const ModelJoin& join) {
               return std::any_of(join.gates.begin(), join.gates.end(),
                                  [&](const ModelGate& gate) { return gate.node == node; });
           });
}

Blocks::Blocks(const Circuit& circuit, const Kinds& kinds,
               const std::vector<std::vector<NodeId>>& joined, bool has_meters)
    : tables_(circuit, kinds, joined, has_meters), states_(circuit.cells.size(), State::New),
      models_(circuit.cells.size()) {}

Blocks::~Blocks() = default;

const BlockModel* Blocks::model(CellId id) {
    if (states_[id] == State::New) {
        // The cells in it first. (They can be many levels deep, so this is a list and no
        // recursion.)
        std::vector<CellId> cells = {id};
        for (size_t k = 0; k < cells.size(); ++k) {
            const CellTable& table = tables_[cells[k]];
            if (table.transistors == 0 || table.transistors > kMostTransistors ||
                table.has_unknown) {
                states_[cells[k]] = State::Opened;
                continue;
            }
            const std::vector<Call>& calls = tables_.circuit().cells[cells[k]].calls;
            for (size_t c = 0; c < calls.size(); ++c) {
                const CellId below = calls[c].cell;
                if (table.kinds[table.devices + c].does == Does::Cell &&
                    states_[below] == State::New &&
                    std::find(cells.begin(), cells.end(), below) == cells.end()) {
                    cells.push_back(below);
                }
            }
        }
        std::sort(cells.begin(), cells.end());
        for (const CellId cell : cells) {
            if (states_[cell] == State::New) make(cell);
        }
    }
    return states_[id] == State::Step ? models_[id].get() : nullptr;
}

void Blocks::make(CellId id) {
    const Cell& cell = tables_.circuit().cells[id];
    states_[id] = State::Opened;
    for (const Call& call : cell.calls) {
        if (states_[call.cell] == State::Step && models_[call.cell]->has_state) return;
    }
    auto model = std::make_unique<BlockModel>();
    const size_t pins = tables_.shared() + cell.ports;
    model->pins.resize(pins);
    Drivers drivers(*this, id);
    const auto has_pin = [&](NodeId node) {
        return tables_[id].pins.has(node) ||
               (node < tables_.shared() && tables_[id].has_shared[node]);
    };
    // What is only a part of a stage, or of a register, is no step by itself: an open drain, the
    // transistors of a bit that an extraction puts in two cells, two inverters in a ring that
    // others write. Nor is what makes a supply: a power switch, a regulator.
    bool is_part = false;
    for (NodeId node = 0; node < pins; ++node) {
        if (tables_.supply(id, node) != 0) {
            if (node >= tables_.shared()) model->rails.push_back(node);
            if (has_pin(node) && makes_supply(drivers, node)) is_part = true;
            continue;
        }
        if (!has_pin(node)) continue;
        PinReader reader(drivers, node, *model);
        model->pins[node] = reader.read();
        const PinModel& pin = model->pins[node];
        const Decision& decision = drivers.decide(drivers.flat().net(0, node));
        const bool is_one_side = !pin.inputs.empty() && !(decision.up && decision.down);
        if (pin.drives && !pin.is_fed && is_one_side) is_part = true;
        if (!decision.loop.empty() && pin.inputs.empty()) is_part = true;
    }
    if (is_part) return;
    for (const PinModel& pin : model->pins) {
        for (const ModelInput& input : pin.inputs) {
            model->pins[input.node].is_read = true;
            if (input.is_held) model->has_state = true;
        }
        for (const ModelJoin& join : pin.joins) {
            for (const ModelGate& gate : join.gates) model->pins[gate.node].is_read = true;
        }
    }
    for (NodeId node = 0; node < pins; ++node) {
        PinModel& pin = model->pins[node];
        // (a keeper that reads the output of its own cell takes no signal in)
        pin.ends = !pin.is_read && !pin.drives && has_pin(node) && tables_.supply(id, node) == 0 &&
                   drivers.ties().on(drivers.flat().net(0, node)).is_read;
    }
    models_[id] = std::move(model);
    states_[id] = State::Step;
}

} // namespace spice::signal
