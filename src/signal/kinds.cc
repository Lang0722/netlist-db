#include "signal/kinds.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#include "elab/circuit_names.h"
#include "spice/netlist.h"
#include "text/chars.h"

namespace spice::signal {

using std::size_t;
using std::string_view;

namespace {

// The wells around an RF transistor are pins after the bulk.
constexpr size_t kMostTransistorPins = 6;
// So many bulks on supplies are enough to know a type.
constexpr size_t kEnoughBulks = 100;

// 'n' or 'p' of a transistor; 0: not known
struct Type {
    char type = 0;
    bool is_sure = false; // by its card, not by its name
};

// What there is to see of a cell from outside. It is the same for all cells of a definition
struct Looks {
    DeviceName name;
    size_t pins = 0;
    bool has_size = false;        // on one of its X lines, or as defaults
    bool has_usual_ports = false; // `d g s b`, in the order of an M line
    bool has_other_order = false; // `b d g s`
    // No designer writes models into a cell, or has a netlist in the sections of a library
    bool is_of_kit = false;
    char by_bulks = 0; // the type that the supplies on its bulks tell
};

// The MOSFETs in a cell and in the blocks below it
struct Inside {
    size_t count = 0; // 2: or more
    Type type;        // of the only one, or of all when `is_mixed` is false
    bool is_mixed = false;
    bool is_alone = false; // the cell has nothing but the only one
    bool is_empty = false;
    bool has_blocks = false;
    // Where the pins of the only one go out: the numbers of the ports; kNoId: it is not known
    std::array<std::uint32_t, 4> ports{};
};

DeviceKind block() {
    DeviceKind kind;
    kind.does = Does::Cell;
    return kind;
}

DeviceKind transistor(RecordKind line, char type, size_t pins) {
    DeviceKind kind;
    kind.does = Does::Switch;
    kind.type = type;
    kind.line = line;
    kind.first = kDrain;
    kind.gate = kGate;
    kind.second = kSource;
    if (pins > kBulk) kind.body = kBulk;
    return kind;
}

// What an X line is by a name that is not that of a MOSFET: Does::Unknown when nothing has such a
// name and so many pins
DeviceKind other_device(const DeviceName& name, size_t pins) {
    const auto two_pins = [&](Does does, size_t most_pins) {
        DeviceKind kind;
        if (pins >= 2 && pins <= most_pins) kind.does = does, kind.line = name.line;
        return kind;
    };
    switch (name.line) {
    // (it has its two pins, and up to three of shields and wells)
    case RecordKind::Capacitor: return two_pins(Does::Couple, 5);
    case RecordKind::Inductor: return two_pins(Does::Join, 4);
    case RecordKind::Resistor: return two_pins(Does::Join, 3);
    case RecordKind::Diode: return two_pins(Does::Clamp, 3);
    case RecordKind::Bjt:
        return pins >= 3 && pins <= 5 ? transistor(name.line, name.type, pins) : DeviceKind{};
    default: return {};
    }
}

// The type of a MOSFET that is a cell in which none is seen; 0: it is none. `is_empty`: the netlist
// does not have the cell, or a stub of it. `has_blocks`: there are other cells in it
char hidden_type(const Looks& at, bool is_empty, bool has_blocks) {
    if (at.pins <= kSource || at.pins > kMostTransistorPins || at.has_other_order) return 0;
    const bool is_hidden = is_empty || at.is_of_kit, is_mosfet = at.name.line == RecordKind::Mosfet;
    if (!is_mosfet) {
        if (!is_hidden || !at.has_size || !at.has_usual_ports) return 0;
        return at.by_bulks != 0 ? at.by_bulks : 'n';
    }
    if (at.has_size && at.has_usual_ports) return at.name.type;
    if (has_blocks && !at.is_of_kit) return 0;
    const bool has_sign = at.has_size || at.has_usual_ports;
    const bool is_one = at.name.is_sure ? has_sign || at.pins == kBulk + 1
                                        : has_sign && is_hidden && at.pins > kBulk;
    return is_one ? at.name.type : '\0';
}

// An X line whose cell the netlist does not have
DeviceKind kind_of_missing(string_view name, size_t pins, bool has_size) {
    Looks at;
    at.name = device_in(name);
    at.pins = pins;
    at.has_size = has_size;
    const char type = hidden_type(at, true, false);
    return type != 0 ? transistor(RecordKind::Mosfet, type, pins) : other_device(at.name, pins);
}

// Whether the parameters have the size of a transistor
bool has_size(string_view text, const std::vector<KeyValue>& params) {
    bool has_width = false, has_length = false;
    for (const KeyValue& p : params) {
        const DeviceSize size = size_in(text_of(text, p.key));
        if (size == DeviceSize::Fingers || size == DeviceSize::Fins) return true;
        has_width = has_width || size == DeviceSize::Width;
        has_length = has_length || size == DeviceSize::Length;
    }
    return has_width && has_length;
}
bool has_size(const ElementLine& line) {
    return has_size(line.file->text, line.subckt_call().params);
}

// The ports of a small cell, and its resistors and inductors: in a device they are its contacts and
// wires
class Terminals {
  public:
    Terminals(const Circuit& circuit, const Kinds& kinds, CellId id)
        : shared_(circuit.shared_nodes.size()), ports_(ports_of(circuit, id)) {
        kinds.for_each_line(
            circuit.cells[id],
            [&](const ElementLine&, const std::vector<NodeId>& nodes, const DeviceKind& kind) {
                if (kind.does != Does::Join || nodes.size() < 2) return;
                wires_[nodes[0]].push_back(nodes[1]);
                wires_[nodes[1]].push_back(nodes[0]);
            });
    }

    // The number of the port to which the wires lead from a node, the nearest one: that at the node
    // itself, if there is one. kNoId: to none
    std::uint32_t port_from(NodeId node) const {
        const std::uint32_t own = port_at(node);
        return own != kNoId ? own : other_port_from(node);
    }
    // The same for a port: another one
    std::uint32_t port_from_port(std::uint32_t port) const {
        return other_port_from(ports_[port].node);
    }

  private:
    std::uint32_t port_at(NodeId node) const {
        if (node == kNoId || node < shared_) return kNoId;
        const auto port = std::find_if(ports_.begin(), ports_.end(),
                                       [&](const PortNode& one) { return one.node == node; });
        return port == ports_.end() ? kNoId : static_cast<std::uint32_t>(port - ports_.begin());
    }
    std::uint32_t other_port_from(NodeId start) const {
        std::vector<NodeId> way{start};
        std::unordered_set<NodeId> seen{start};
        for (size_t at = 0; at < way.size(); ++at) {
            const std::uint32_t port = at == 0 ? kNoId : port_at(way[at]);
            if (port != kNoId) return port;
            const auto next = wires_.find(way[at]);
            if (way[at] < shared_ || next == wires_.end()) continue; // (the ground is no wire)
            for (const NodeId node : next->second) {
                if (seen.insert(node).second) way.push_back(node);
            }
        }
        return kNoId;
    }

    size_t shared_;
    const std::vector<PortNode> ports_;
    std::unordered_map<NodeId, std::vector<NodeId>> wires_;
};

} // namespace

class KindFinder {
  public:
    explicit KindFinder(Kinds& kinds) : circuit_(kinds.circuit_), kinds_(kinds) {}
    void find();

  private:
    void look_at_definitions();
    void look_at_calls();
    void find_types();
    Inside look_into(CellId id) const;
    bool is_in_place(const Cell& cell, const Inside& inside) const;
    char mosfet_type(CellId id) const;
    bool is_one_device(CellId id, RecordKind line) const;
    DeviceKind kind_of_cell(CellId id) const;
    const Looks& looks_of(CellId id) const { return looks_[definition_[id]]; }

    const Circuit& circuit_;
    Kinds& kinds_;
    std::vector<Type> models_;       // by ModelId
    std::vector<Looks> looks_;       // by definition
    std::vector<size_t> definition_; // by CellId
    std::vector<Inside> insides_;    // the same
};

Kinds::Kinds(const Circuit& circuit) : circuit_(circuit) { KindFinder(*this).find(); }

void KindFinder::find() {
    look_at_definitions();
    look_at_calls();
    find_types();
    for (const Type& type : models_) kinds_.types_.push_back(type.type);
    for (size_t k = 0; k < kinds_.missing_.size(); ++k) {
        Kinds::Missing& one = kinds_.missing_[k];
        if (one.pins != 0) {
            one.kind = kind_of_missing(circuit_.models[k].name, one.pins, one.has_size);
        }
    }
    for (CellId id = 0; id < circuit_.cells.size(); ++id) { // (it comes after those that it calls)
        insides_.push_back(look_into(id));
        kinds_.cells_.push_back(kind_of_cell(id));
    }
}

void KindFinder::look_at_definitions() {
    std::unordered_map<const SubcktDef*, size_t> places;
    for (const Cell& cell : circuit_.cells) {
        const auto [place, is_new] = places.emplace(cell.def, looks_.size());
        definition_.push_back(place->second);
        if (!is_new) continue;
        Looks& at = looks_.emplace_back();
        if (cell.def == nullptr) continue;
        const Subckt& def = *cell.def->def;
        const string_view text = cell.def->file->text;
        at.name = device_in(cell.def->name());
        at.pins = def.ports.size();
        at.has_size = has_size(text, def.params);
        at.has_usual_ports = at.pins > 0;
        for (size_t k = 0; k < std::min<size_t>(kBulk + 1, at.pins); ++k) {
            const size_t place = place_of_pin(RecordKind::Mosfet, text_of(text, def.ports[k]));
            at.has_usual_ports = at.has_usual_ports && place == k;
            at.has_other_order = at.has_other_order || (place != k && place != kNoPlace);
        }
        at.is_of_kit = !def.body.models.empty() || !def.body.encrypted_blocks.empty() ||
                       !cell.def->file->section.empty();
    }
}

void KindFinder::look_at_calls() {
    kinds_.missing_.resize(circuit_.models.size());
    for (const Cell& cell : circuit_.cells) {
        for (const Call& call : cell.calls) {
            Looks& at = looks_[definition_[call.cell]];
            at.has_size = at.has_size || has_size(*call.line);
        }
        for (const BlackBox& box : cell.black_boxes) {
            if (box.model == kNoId) continue;
            Kinds::Missing& one = kinds_.missing_[box.model];
            if (one.pins == 0) one.pins = box.nodes.size();
            one.has_size = one.has_size || has_size(*box.line);
        }
    }
}

// The type of a model is on its card. Without one, as in a CDL export, its name tells it, else the
// supplies that the bulks are on. So it is with a cell around a transistor
void KindFinder::find_types() {
    for (const ModelCard& card : circuit_.models) {
        switch (card.type()) {
        case ModelType::Nmos:
        case ModelType::Npn:
        case ModelType::Njf: models_.push_back({'n', true}); break;
        case ModelType::Pmos:
        case ModelType::Pnp:
        case ModelType::Pjf: models_.push_back({'p', true}); break;
        default: models_.push_back({transistor_type(card.name), false});
        }
    }
    struct Bulks {
        size_t ground = 0, power = 0;
        void add(char supply) { ground += supply == 'n', power += supply == 'p'; }
        bool is_enough() const { return ground + power >= kEnoughBulks; }
        char type() const { return ground == power ? '\0' : ground > power ? 'n' : 'p'; }
    };
    std::vector<Bulks> of_models(models_.size()), of_definitions(looks_.size());
    std::vector<bool> is_bipolar(models_.size());
    for (const Cell& cell : circuit_.cells) {
        const auto add = [&](Bulks& bulks, NodeId node) {
            if (!bulks.is_enough()) bulks.add(supply_type(node_name(circuit_, cell, node)));
        };
        for (const Device& q : cell.bjts) { // (only `npn` and `pnp` tell the type of a Q line)
            if (q.model == kNoId || is_bipolar[q.model]) continue;
            is_bipolar[q.model] = true;
            if (models_[q.model].is_sure) continue;
            const DeviceName name = device_in(circuit_.models[q.model].name);
            models_[q.model].type = name.line == RecordKind::Bjt ? name.type : '\0';
        }
        for (const MosfetDevice& m : cell.mosfets) {
            if (m.model == kNoId || models_[m.model].type != 0 || m.node(kBulk) == kNoId) continue;
            add(of_models[m.model], m.nodes[kBulk]);
        }
        for (const Call& call : cell.calls) {
            const size_t definition = definition_[call.cell];
            const Looks& at = looks_[definition];
            if (at.name.type != 0 || at.pins <= kBulk || at.pins > kMostTransistorPins) continue;
            add(of_definitions[definition], call.nodes[kBulk]);
        }
    }
    for (size_t k = 0; k < models_.size(); ++k) {
        if (models_[k].type == 0) models_[k].type = of_models[k].type();
    }
    for (size_t k = 0; k < looks_.size(); ++k) looks_[k].by_bulks = of_definitions[k].type();
}

Inside KindFinder::look_into(CellId id) const {
    const Cell& cell = circuit_.cells[id];
    Inside all;
    std::array<NodeId, 4> pins{}; // of the first transistor
    const auto add = [&](size_t count, const Type& type, bool is_mixed, auto node_at) {
        if (all.count == 0) {
            for (size_t k = 0; k < pins.size(); ++k) pins[k] = node_at(k);
        }
        all.is_mixed = all.is_mixed || is_mixed ||
                       (all.type.type != 0 && type.type != 0 && all.type.type != type.type);
        if (all.type.type == 0) all.type = type;
        all.count = std::min<size_t>(2, all.count + count);
    };
    for (const MosfetDevice& d : cell.mosfets) {
        add(1, d.model == kNoId ? Type{} : models_[d.model], false,
            [&](size_t k) { return d.node(k); });
        if (all.is_mixed) break; // (nothing more to know)
    }
    for (const BlackBox& box : cell.black_boxes) {
        const DeviceKind kind = kinds_.of(box);
        if (kind.is_mosfet()) {
            add(1, Type{kind.type, false}, false, [&](size_t k) { return box.node(k); });
        }
        all.has_blocks = all.has_blocks || kind.is_block();
    }
    bool is_inner_alone = true;
    for (const Call& call : cell.calls) {
        const DeviceKind& kind = kinds_.of(call);
        const Inside& inner = insides_[call.cell];
        if (kind.is_mosfet()) {
            add(1, Type{kind.type, inner.type.is_sure}, false,
                [&](size_t k) { return k < call.nodes.size() ? call.nodes[k] : kNoId; });
        } else if (inner.count != 0) {
            add(inner.count, inner.type, inner.is_mixed, [&](size_t k) {
                return inner.ports[k] == kNoId ? kNoId : call.nodes[inner.ports[k]];
            });
            is_inner_alone = inner.is_alone;
        }
        all.has_blocks = all.has_blocks || kind.is_block();
    }
    const size_t parts = device_count(cell) + cell.calls.size();
    all.is_empty = parts == 0;
    all.is_alone = all.count == 1 && parts == 1 && is_inner_alone;
    all.ports.fill(kNoId);
    if (all.count != 1 || looks_of(id).pins > kMostTransistorPins) return all;
    const Terminals terminals(circuit_, kinds_, id);
    for (size_t k = 0; k < pins.size(); ++k) all.ports[k] = terminals.port_from(pins[k]);
    return all;
}

// Whether the only transistor in a cell has its pins where an M line has them. (Drain and source
// can stand the other way round)
bool KindFinder::is_in_place(const Cell& cell, const Inside& inside) const {
    // (`.connect` joins two ports: they have one name then)
    const std::vector<string_view>& names = cell.port_names;
    const auto is_at = [&](size_t pin, size_t port) {
        const size_t at = inside.ports[pin];
        return at == kNoId || at == port ||
               (at < names.size() && port < names.size() &&
                equals_ignore_case(names[at], names[port]));
    };
    return inside.ports[kGate] != kNoId && is_at(kGate, kGate) && is_at(kBulk, kBulk) &&
           ((is_at(kDrain, kDrain) && is_at(kSource, kSource)) ||
            (is_at(kDrain, kSource) && is_at(kSource, kDrain)));
}

// 'n' or 'p' of a cell that stands for a MOSFET, else 0
char KindFinder::mosfet_type(CellId id) const {
    const Looks& at = looks_of(id);
    const Inside& inside = insides_[id];
    if (inside.count == 0) return hidden_type(at, inside.is_empty, inside.has_blocks);
    if (at.pins <= kSource || at.pins > kMostTransistorPins || at.has_other_order) return 0;
    const bool is_mosfet = at.name.line == RecordKind::Mosfet;
    if (inside.count > 1) { // (some PDKs make one of two: the channel and its edges)
        if (!at.is_of_kit || !at.has_usual_ports || (inside.is_mixed && !is_mosfet)) return 0;
    } else {
        // A designer's own cell around a transistor can have a load in it, `.subckt amp out in vss
        // sub w=1u l=1u`: it needs more signs
        const int signs = at.has_size + at.has_usual_ports + at.is_of_kit;
        if (inside.is_alone ? signs + at.name.is_sure < 1 : signs + is_mosfet < 2) return 0;
        if (!at.has_usual_ports && !is_in_place(circuit_.cells[id], inside)) return 0;
    }
    const char type = inside.is_mixed ? '\0' : inside.type.type;
    if (type != 0 && inside.type.is_sure) return type;
    if (at.name.is_sure) return at.name.type;
    for (const char one : {type, at.name.type, at.by_bulks}) {
        if (one != 0) return one;
    }
    return 'n';
}

// Whether a cell with the name of another device, a `line`, is one. A cell that a designer has
// drawn can be called so as well: `res_divider`, `esd_diodes`, `cap_dac`
bool KindFinder::is_one_device(CellId id, RecordKind line) const {
    const Cell& cell = circuit_.cells[id];
    const Subckt& def = *cell.def->def;
    const size_t pins = def.ports.size();
    for (size_t k = 0; k < pins; ++k) {
        const size_t place = place_of_pin(line, text_of(cell.def->file->text, def.ports[k]));
        if (place != k && place != kNoPlace) return false;
    }
    if (looks_of(id).is_of_kit || insides_[id].is_empty) return true;
    if (insides_[id].count != 0) return false;
    // (one X line of such a device can be what the cell is around)
    size_t calls = 0, bipolars = 0;
    bool has_other = false;
    kinds_.for_each_line(
        cell, [&](const ElementLine& part, const std::vector<NodeId>&, const DeviceKind& kind) {
            const bool is_call = part.kind() == RecordKind::SubcktCall;
            calls += is_call;
            bipolars += kind.line == RecordKind::Bjt;
            has_other = has_other || (is_call && kind.line != line);
        });
    if (calls > 1 || bipolars > 1 || has_other) return false;
    if (line == RecordKind::Capacitor || line == RecordKind::Bjt) return true;
    // All of it is between its two pins, and a third one is its well.
    const Terminals terminals(circuit_, kinds_, id);
    for (std::uint32_t k = 2; k < pins; ++k) {
        if (terminals.port_from_port(k) != kNoId) return false;
    }
    const auto is_at_well = [&](NodeId node) {
        const std::uint32_t port = terminals.port_from(node);
        return port != kNoId && port >= 2;
    };
    return line != RecordKind::Diode ||
           std::none_of(cell.diodes.begin(), cell.diodes.end(), [&](const Device& d) {
               return is_at_well(d.node(0)) || is_at_well(d.node(1));
           });
}

DeviceKind KindFinder::kind_of_cell(CellId id) const {
    if (circuit_.cells[id].def == nullptr || id == circuit_.root_cell) return block();
    const Looks& at = looks_of(id);
    if (const char type = mosfet_type(id); type != 0) {
        return transistor(RecordKind::Mosfet, type, at.pins);
    }
    const DeviceKind kind = other_device(at.name, at.pins);
    return !kind.is_block() && is_one_device(id, kind.line) ? kind : block();
}

DeviceKind Kinds::of(const Device& device) const {
    DeviceKind kind;
    const size_t pins = device.nodes.size();
    kind.line = device.line->kind();
    switch (kind.line) {
    case RecordKind::Mosfet:
    case RecordKind::Bjt:
    case RecordKind::Jfet:
        if (pins >= 3) {
            return transistor(kind.line, device.model == kNoId ? '\0' : types_[device.model], pins);
        }
        break;
    case RecordKind::Resistor: kind.does = Does::Join; break;
    case RecordKind::Inductor: kind.does = pins == 2 ? Does::Join : Does::Unknown; break;
    case RecordKind::Capacitor: kind.does = Does::Couple; break;
    case RecordKind::Diode: kind.does = Does::Clamp; break;
    case RecordKind::VoltageSource:
    case RecordKind::Port: kind.does = Does::Hold; break;
    case RecordKind::CurrentSource: kind.does = Does::Feed; break;
    case RecordKind::ControlledSource: kind.does = Does::Follow; break;
    case RecordKind::MutualInductor: kind.does = Does::Nothing; break;
    case RecordKind::SubcktCall:
        if (device.model != kNoId) {
            const Missing& one = missing_[device.model];
            return one.pins == pins
                       ? one.kind
                       : kind_of_missing(circuit_.models[device.model].name, pins, one.has_size);
        }
        break;
    default: break;
    }
    if (kind.does != Does::Nothing && pins < 2) kind.does = Does::Unknown;
    return kind;
}

DeviceKind Kinds::of(const Cell& cell, size_t line) const {
    const size_t devices = device_count(cell);
    return line < devices ? of(device_at(cell, line)) : of(cell.calls[line - devices]);
}

} // namespace spice::signal
