#include "signal/wires.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <string_view>

#include "elab/circuit_names.h"
#include "text/chars.h"

namespace spice::signal {

using std::size_t;
using std::string_view;

namespace {

constexpr double kMostOhms = 1000;
constexpr size_t kFewest = 8;   // resistors or capacitors of an extraction
constexpr size_t kEnough = 1000; // different values of them

constexpr char kHeld = 'v'; // the type of a node that a source holds

// A line of a cell: a device, or a call of a cell with its own wires
struct Line {
    const Device* device = nullptr;
    const std::vector<NodeId>& nodes;
    const Wires* below = nullptr;
    DeviceKind kind;
};

template <class F>
void for_each_line(const Cell& cell, const std::vector<DeviceKind>& kinds,
                   const std::vector<Wires>& known, F f) {
    size_t number = 0;
    for_each_list(cell, [&](const auto& list) {
        for (const Device& device : list) f(Line{&device, device.nodes, nullptr, kinds[number++]});
    });
    for (const Call& call : cell.calls) {
        f(Line{nullptr, call.nodes, &known[call.cell], kinds[number++]});
    }
}

std::uint8_t channel_of(char type) {
    if (type == 'n') return kHasN;
    return type == 'p' ? kHasP : kHasN | kHasP;
}

// Whether an analysis gives the source other values than the one that it has now
bool is_swept(const Circuit& circuit, const ElementLine& line) {
    using Kind = LoopVariable::Kind;
    const Value& dc = line.source().dc;
    const bool reads_parameter = dc.is_set() && !dc.is_number();
    for (const AnalysisPlan& plan : circuit.analyses) {
        for (const Loop& loop : plan.loops) {
            for (const LoopVariable& variable : loop.variables) {
                if (variable.kind == Kind::Source && variable.source != nullptr &&
                    variable.source->name().data() == line.name().data()) {
                    return true;
                }
                // (which one it reads, also through others, is not looked up)
                if (variable.kind == Kind::Parameter && reads_parameter) return true;
            }
        }
    }
    return false;
}

bool is_zero_source(const Circuit& circuit, const SourceDevice& source) {
    return source.dc == 0 && source.function.empty() && !source.has_ac &&
           !is_swept(circuit, *source.line);
}
bool is_zero_source(const Circuit& circuit, const Line& line) {
    return line.device != nullptr && line.kind.does == Does::Hold &&
           line.device->line->kind() == RecordKind::VoltageSource &&
           is_zero_source(circuit, static_cast<const SourceDevice&>(*line.device));
}

// A resistor that an extraction can have written, with its value
bool has_plain_value(const Line& line, double& ohms) {
    if (line.device == nullptr || !can_be_wire(*line.device)) return false;
    ohms = static_cast<const PassiveDevice&>(*line.device).value;
    return true;
}

// Whether three digits are enough to write the value of the line, or an expression gives it
bool is_round(const Line& line) {
    const Passive& written = line.device->line->passive();
    if (!written.word.is_number() && !written.key.is_number()) return true;
    const double value = static_cast<const PassiveDevice&>(*line.device).value;
    if (value == 0 || !std::isfinite(value)) return true;
    const double size = std::abs(value);
    const double digits = size * std::pow(10, 2 - std::floor(std::log10(size)));
    return std::abs(digits - std::round(digits)) < 1e-6 * digits;
}

bool has_plain_capacitor(const Line& line) {
    return line.device != nullptr && line.device->line->kind() == RecordKind::Capacitor &&
           line.device->model == kNoId && static_cast<const PassiveDevice&>(*line.device).has_value;
}

// The values of the resistors, or of the capacitors, that a cell can have from an extraction
struct Values {
    std::vector<double> own; // without those that are no sign of one
    size_t all = 0;
    size_t odd = 0; // not round

    // In a cell with so many transistors. An engineer draws few of them, or equal parts.
    bool are_many(size_t transistors) {
        if (all < kFewest || 2 * all < transistors) return false;
        std::sort(own.begin(), own.end());
        own.erase(std::unique(own.begin(), own.end()), own.end());
        return 2 * own.size() >= all || own.size() >= kEnough;
    }
    bool are_odd() const { return all > 0 && 2 * odd >= all; }
};

// What the resistors and the capacitors of a cell are
struct Extracted {
    bool has_resistors = false;
    size_t capacitors = 0;
    bool is_net = false;    // nothing else is in the cell
    bool has_nets = false; // it calls such a cell
};

Extracted find_extracted(const Cell& cell, const std::vector<DeviceKind>& kinds,
                         const std::vector<Wires>& known) {
    Extracted found;
    Values resistors, capacitors;
    size_t transistors = 0, others = 0;
    for_each_line(cell, kinds, known, [&](const Line& line) {
        double ohms = 0;
        if (line.kind.does == Does::Switch) ++transistors;
        if (has_plain_value(line, ohms)) {
            ++resistors.all;
            resistors.own.push_back(ohms);
            if (!is_round(line)) ++resistors.odd;
        } else if (has_plain_capacitor(line)) {
            ++capacitors.all;
            if (is_round(line)) return;
            ++capacitors.odd;
            capacitors.own.push_back(static_cast<const PassiveDevice&>(*line.device).value);
        } else if (line.below != nullptr && line.below->is_net) {
            found.has_nets = true;
        } else {
            ++others;
        }
    });
    const bool is_sure = found.has_nets || others == 0;
    found.has_resistors = (is_sure && resistors.are_odd()) || resistors.are_many(transistors);
    found.is_net =
        others == 0 && (found.has_resistors || (found.has_nets && resistors.all == 0));
    if (found.has_resistors || found.is_net || (found.has_nets && capacitors.are_odd()) ||
        capacitors.are_many(transistors)) {
        found.capacitors = capacitors.all;
    }
    return found;
}

bool is_number(string_view name) {
    return std::all_of(name.begin(), name.end(), is_ascii_digit);
}

class Joiner {
  public:
    Joiner(const Circuit& circuit, const Cell& cell)
        : circuit_(circuit), cell_(cell),
          outer_(static_cast<NodeId>(circuit.shared_nodes.size() + cell.ports)),
          nodes_(static_cast<NodeId>(outer_ + cell.nodes.size())), above_(nodes_), stands_(nodes_),
          types_(nodes_, 0), traits_(nodes_, 0) {
        std::iota(above_.begin(), above_.end(), NodeId{0});
        std::iota(stands_.begin(), stands_.end(), NodeId{0});
        for (NodeId node = 0; node < nodes_; ++node) {
            const string_view name = name_of(node);
            types_[node] = node == kGround || (node >= circuit.shared_nodes.size() &&
                                               node < outer_ && is_ground_name(name))
                               ? 'n'
                               : supply_type(name);
        }
    }

    // (the nodes in an instance, which a line here names, have their nets there)
    bool has(NodeId node) const { return node < nodes_; }
    bool is_outer(NodeId node) const { return node < outer_; }
    bool is_plain(NodeId node) { return !is_outer(stands_[find(node)]) && types_[find(node)] == 0; }

    void add_trait(NodeId node, std::uint8_t trait) {
        if (has(node)) traits_[find(node)] |= trait;
    }
    void hold(NodeId node) {
        if (has(node) && types_[node] == 0) types_[node] = kHeld;
    }

    // The nodes of one DSPF net; `node` gives its name.
    void join_given(NodeId other, NodeId node) {
        NodeId a = find(node), b = find(other);
        if (a == b) return;
        if (is_outer(stands_[a]) && is_outer(stands_[b])) {
            add_outside(stands_[a], stands_[b]);
            return;
        }
        merge(a, b, is_outer(stands_[b]) ? stands_[b] : stands_[a]);
    }

    void join(NodeId one, NodeId other) {
        if (!has(one) || !has(other)) return;
        const NodeId a = find(one), b = find(other);
        if (a == b) return;
        const bool a_out = is_outer(stands_[a]), b_out = is_outer(stands_[b]);
        if (a_out && b_out) {
            add_outside(stands_[a], stands_[b]);
            return;
        }
        if (types_[a] != 0 && types_[b] != 0 && (types_[a] != types_[b] || types_[a] == kHeld)) {
            return;
        }
        if (types_[a] != 0 && types_[b] == 0 && !is_neutral(b, types_[a])) return;
        if (types_[b] != 0 && types_[a] == 0 && !is_neutral(a, types_[b])) return;
        if (a_out || b_out) {
            merge(a, b, stands_[a_out ? a : b]);
        } else if ((types_[a] != 0) != (types_[b] != 0)) {
            merge(a, b, stands_[types_[a] != 0 ? a : b]);
        } else {
            merge(a, b, better_name(stands_[a], stands_[b]));
        }
    }

    Wires take() {
        Wires made;
        made.outside = std::move(outside_);
        std::sort(made.outside.begin(), made.outside.end());
        made.outside.erase(std::unique(made.outside.begin(), made.outside.end()),
                           made.outside.end());
        for (NodeId node = 0; node < outer_; ++node) made.traits.push_back(traits_[find(node)]);
        if (!has_joined_) return made;
        made.net_of.resize(nodes_ + cell_.inner_nodes.size());
        std::iota(made.net_of.begin(), made.net_of.end(), NodeId{0});
        for (NodeId node = 0; node < nodes_; ++node) made.net_of[node] = stands_[find(node)];
        return made;
    }

  private:
    string_view name_of(NodeId node) const { return node_name(circuit_, cell_, node); }

    NodeId find(NodeId node) {
        while (above_[node] != node) node = above_[node] = above_[above_[node]];
        return node;
    }

    // Nothing is on it that a supply does not have
    bool is_neutral(NodeId root, char type) const {
        const std::uint8_t has = traits_[root];
        if (type == kHeld) return has == 0 || has == kHasN || has == kHasP;
        return (has & ~channel_of(type)) == 0;
    }

    // The one that an engineer wrote, and not the extraction: no number, and a short one
    NodeId better_name(NodeId a, NodeId b) const {
        const string_view name_a = name_of(a), name_b = name_of(b);
        if (is_number(name_a) != is_number(name_b)) return is_number(name_a) ? b : a;
        if (name_a.size() != name_b.size()) return name_a.size() < name_b.size() ? a : b;
        return std::min(a, b);
    }

    void merge(NodeId a, NodeId b, NodeId stands) {
        above_[b] = a;
        stands_[a] = stands;
        if (types_[a] == 0) types_[a] = types_[b];
        traits_[a] |= traits_[b];
        has_joined_ = true;
    }

    void add_outside(NodeId a, NodeId b) {
        outside_.emplace_back(std::min(a, b), std::max(a, b));
    }

    const Circuit& circuit_;
    const Cell& cell_;
    const NodeId outer_; // the shared nodes and the ports are before it
    const NodeId nodes_;
    std::vector<NodeId> above_;
    // By the node at the top of the joined ones
    std::vector<NodeId> stands_;
    std::vector<char> types_; // of a supply, as far as the cell tells it
    std::vector<std::uint8_t> traits_;
    std::vector<std::pair<NodeId, NodeId>> outside_;
    bool has_joined_ = false;
};

// What the line has on its pin at `place`
std::uint8_t trait_at(const Line& line, size_t place, size_t shared) {
    const DeviceKind& kind = line.kind;
    const bool is_end = place == kind.first || place == kind.second;
    switch (kind.does) {
    case Does::Switch:
        if (place == kind.gate) return kHasGate;
        return is_end ? channel_of(kind.type) : std::uint8_t{0};
    case Does::Hold:
    case Does::Feed: return kHasSource;
    case Does::Follow: return is_end ? kHasSource : kHasGate;
    case Does::Unknown: return kHasOther;
    // NOLINTNEXTLINE(clang-analyzer-core*): a call has the wires of its cell
    case Does::Cell: return line.below->traits[shared + place];
    default: return 0;
    }
}

} // namespace

bool can_be_wire(const Device& device) {
    if (device.line->kind() != RecordKind::Resistor || device.model != kNoId) return false;
    const auto& resistor = static_cast<const PassiveDevice&>(device);
    return resistor.has_value && resistor.value >= 0 && resistor.value < kMostOhms;
}

bool has_zero_source(const Circuit& circuit) {
    return std::any_of(circuit.cells.begin(), circuit.cells.end(), [&](const Cell& cell) {
        return std::any_of(
            cell.voltage_sources.begin(), cell.voltage_sources.end(),
            [&](const SourceDevice& source) { return is_zero_source(circuit, source); });
    });
}

Wires find_wires(const Circuit& circuit, CellId id, const std::vector<DeviceKind>& kinds,
                 const std::vector<Wires>& known, const std::vector<NodeId>& given,
                 bool has_meters) {
    const Cell& cell = circuit.cells[id];
    Joiner joiner(circuit, cell);
    const size_t shared = circuit.shared_nodes.size();
    const Extracted extracted = find_extracted(cell, kinds, known);
    std::vector<std::pair<NodeId, NodeId>> wires;
    size_t resistors = 0;
    for_each_line(cell, kinds, known, [&](const Line& line) {
        const std::vector<NodeId>& nodes = line.nodes;
        double ohms = 0;
        const bool is_meter = is_zero_source(circuit, line);
        if (is_meter && !has_meters) return; // (it does nothing to its nets)
        if (is_meter || (extracted.has_resistors && has_plain_value(line, ohms))) {
            if (line.kind.does == Does::Join) ++resistors;
            wires.emplace_back(nodes[0], nodes[1]);
            return;
        }
        for (size_t k = 0; k < nodes.size(); ++k) {
            joiner.add_trait(nodes[k], trait_at(line, k, shared));
            if (line.kind.does == Does::Hold) joiner.hold(nodes[k]);
        }
        if (line.below == nullptr) return;
        for (size_t node = 0; node < shared; ++node) {
            joiner.add_trait(static_cast<NodeId>(node), line.below->traits[node]);
        }
        const auto here = [&](NodeId node) { return node < shared ? node : nodes[node - shared]; };
        for (const auto& [a, b] : line.below->outside) wires.emplace_back(here(a), here(b));
    });
    for (size_t node = 0; node < given.size(); ++node) {
        if (given[node] != node) joiner.join_given(static_cast<NodeId>(node), given[node]);
    }
    // What is between signals first: then a wire to a supply tells of all that is behind it.
    for (const bool is_plain : {true, false}) {
        for (const auto& [a, b] : wires) {
            if (!joiner.has(a) || !joiner.has(b)) continue;
            if (is_plain && (!joiner.is_plain(a) || !joiner.is_plain(b))) continue;
            joiner.join(a, b);
        }
    }
    Wires made = joiner.take();
    made.resistors = resistors;
    made.has_pieces = resistors > 0 || extracted.has_nets || !given.empty();
    made.capacitors = extracted.capacitors;
    made.is_net = extracted.is_net;
    return made;
}

} // namespace spice::signal
