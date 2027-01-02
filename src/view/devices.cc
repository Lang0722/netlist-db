#include "view/devices.h"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "spice/netlist.h"
#include "text/chars.h"

namespace spice::view {

using std::size_t;
using std::string;
using std::string_view;

namespace {

string_view port_name(const Cell& cell, size_t k) {
    return cell.port_names.empty() ? text_of(cell.def->file->text, cell.def->def->ports[k])
                                   : cell.port_names[k];
}

// The name of a net in a cell; "" for one of an instance in it
string_view net_name(const Circuit& circuit, const Cell& cell, NodeId node) {
    const size_t shared = circuit.shared_nodes.size();
    if (node < shared) return circuit.shared_nodes[node];
    const size_t k = node - shared;
    if (k < cell.ports) return port_name(cell, k);
    return k - cell.ports < cell.nodes.size() ? cell.nodes[k - cell.ports] : "";
}

// The number of the port that a node is, or kNoId. (The ports of a cell where the circuit starts
// are own nodes of it)
std::uint32_t port_at(const Circuit& circuit, const Cell& cell, NodeId node) {
    const size_t shared = circuit.shared_nodes.size();
    if (node < shared || node == kNoId) return kNoId;
    if (node - shared < cell.ports) return static_cast<std::uint32_t>(node - shared);
    if (cell.ports != 0) return kNoId;
    const string_view name = net_name(circuit, cell, node);
    for (size_t k = 0; k < cell.def->def->ports.size(); ++k) {
        if (equals_ignore_case(port_name(cell, k), name)) return static_cast<std::uint32_t>(k);
    }
    return kNoId;
}

// Whether the parameters have the size of a transistor
bool has_size(string_view text, const std::vector<KeyValue>& params) {
    bool has_width = false, has_length = false;
    for (const KeyValue& p : params) {
        const Measure measure = measure_in(text_of(text, p.key));
        if (measure == Measure::Fingers || measure == Measure::Fins) return true;
        has_width = has_width || measure == Measure::Width;
        has_length = has_length || measure == Measure::Length;
    }
    return has_width && has_length;
}
bool has_size(const ElementLine& line) {
    return has_size(line.file->text, line.subckt_call().params);
}

// What there is to see of a cell from outside
struct Looks {
    string_view name;
    size_t pins = 0;
    bool has_size = false;
    bool has_usual_ports = false; // `d g s b`, in the order of an M line
    bool has_other_order = false; // `b d g s`
    bool is_of_kit = false; // no designer writes models into a cell, or has a netlist in sections
};

Looks looks_of(const Cell& cell, bool has_size_here) {
    const Subckt& def = *cell.def->def;
    Looks looks{cell.def->name(),
                def.ports.size(),
                has_size_here || has_size(cell.def->file->text, def.params),
                false,
                false,
                false};
    size_t usual = 0;
    const size_t count = std::min<size_t>(kBulk + 1, def.ports.size());
    for (size_t k = 0; k < count; ++k) {
        const string_view name = text_of(cell.def->file->text, def.ports[k]);
        usual += is_in_place("nmos", k, name);
        looks.has_other_order = looks.has_other_order || is_out_of_place("nmos", k, name);
    }
    looks.has_usual_ports = usual == count;
    looks.is_of_kit = !def.body.models.empty() || !def.body.encrypted_blocks.empty() ||
                      !cell.def->file->section.empty();
    return looks;
}

// (the wells around an RF transistor are pins after the bulk)
bool can_be_transistor(const Looks& at) {
    return at.pins > kSource && at.pins <= 6 && !at.has_other_order;
}

TransistorName name_of(const Looks& at) {
    return is_other_device(at.name) ? TransistorName{} : transistor_in(at.name);
}

// The type of a cell in which no transistor is seen, 0: it is none. `is_empty`: the netlist does
// not have the cell, or a stub of it. `has_blocks`: there are other cells in it. `by_supplies`: the
// type that its bulks tell
char hidden_type(const Looks& at, bool is_empty, bool has_blocks, char by_supplies) {
    if (!can_be_transistor(at)) return 0;
    const TransistorName name = name_of(at);
    const bool is_hidden = is_empty || at.is_of_kit;
    if (name.type == 0) {
        return is_hidden && at.has_size && at.has_usual_ports
                   ? (by_supplies != 0 ? by_supplies : 'n')
                   : 0;
    }
    if (at.has_size && at.has_usual_ports) return name.type;
    if (has_blocks && !at.is_of_kit) return 0;
    const bool has_sign = at.has_size || at.has_usual_ports;
    if (name.is_word) return has_sign || at.pins == 4 ? name.type : 0;
    return is_hidden && has_sign && at.pins > kBulk ? name.type : 0;
}

string_view kind_of_type(char type) { return type == 'p' ? "pmos" : "nmos"; }

string_view kind_of_missing(string_view name, size_t pins, bool has_size_here) {
    const char type =
        hidden_type(Looks{name, pins, has_size_here, false, false, false}, true, false, 0);
    return type != 0 ? kind_of_type(type) : other_device_in(name, pins);
}

} // namespace

Devices::Devices(const Circuit& circuit) : circuit_(circuit) {
    find_types();
    missing_.resize(circuit.models.size());
    for (const Cell& cell : circuit.cells) {
        for (const BlackBox& box : cell.black_boxes) {
            if (box.model == kNoId || missing_[box.model].pins != 0) continue;
            const string_view name = circuit.models[box.model].name;
            const size_t pins = box.nodes.size();
            missing_[box.model] = {
                pins, {kind_of_missing(name, pins, false), kind_of_missing(name, pins, true)}};
        }
    }
    for (const Cell& cell : circuit.cells) { // (it comes after those that it calls)
        insides_.push_back(look_into(cell));
        const string_view without = kind_of(cell, insides_.back(), false),
                          with = kind_of(cell, insides_.back(), true);
        cells_.push_back({without, with});
        usual_.push_back(without);
    }
    for (const Cell& cell : circuit.cells) {
        for (const Call& call : cell.calls) {
            if (usual_[call.cell].empty()) usual_[call.cell] = kind_of(call);
        }
    }
}

// The type of a model is on its card. Without one, as in a CDL export, its name tells it, else the
// supplies that the bulks are on
void Devices::find_types() {
    struct Bulks {
        size_t ground = 0, power = 0;
    };
    std::vector<Bulks> models(circuit_.models.size()), cells(circuit_.cells.size());
    std::vector<bool> is_open(circuit_.cells.size()); // (its name does not tell it)
    bool is_any_open = false;
    for (const ModelCard& card : circuit_.models) {
        const bool is_n = card.type() == ModelType::Nmos, is_p = card.type() == ModelType::Pmos;
        models_.push_back(is_n || is_p ? Type{is_n ? 'n' : 'p', true}
                                       : Type{transistor_in(card.name).type, false});
        is_any_open = is_any_open || models_.back().type == 0;
    }
    for (size_t k = 0; k < circuit_.cells.size(); ++k) {
        const SubcktDef* def = circuit_.cells[k].def;
        is_open[k] = def != nullptr && def->def->ports.size() > kBulk &&
                     transistor_in(def->name()).type == 0;
        is_any_open = is_any_open || is_open[k];
    }
    by_supplies_.resize(circuit_.cells.size());
    if (!is_any_open) return;
    auto look = [&](Bulks& bulks, const Cell& cell, NodeId node) {
        if (bulks.ground + bulks.power >= 100) return; // (enough to know it)
        const char rail = rail_in(net_name(circuit_, cell, node));
        bulks.ground += rail == 'n';
        bulks.power += rail == 'p';
    };
    for (const Cell& cell : circuit_.cells) {
        for (const MosfetDevice& d : cell.mosfets) {
            if (d.model != kNoId && models_[d.model].type == 0) {
                look(models[d.model], cell, d.node(kBulk));
            }
        }
        for (const Call& call : cell.calls) {
            if (is_open[call.cell]) look(cells[call.cell], cell, call.nodes[kBulk]);
        }
    }
    const auto type_at = [](const Bulks& bulks) -> char {
        return bulks.ground == bulks.power ? 0 : bulks.ground > bulks.power ? 'n' : 'p';
    };
    for (size_t k = 0; k < models.size(); ++k) {
        if (models_[k].type == 0) models_[k].type = type_at(models[k]);
    }
    for (size_t k = 0; k < cells.size(); ++k) by_supplies_[k] = type_at(cells[k]);
}

Devices::Inside Devices::look_into(const Cell& cell) const {
    Inside all;
    std::array<NodeId, 4> pins{}; // of the first transistor
    auto add = [&](size_t count, const Type& type, bool is_mixed, auto node_at) {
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
        const string_view kind = kind_of(box);
        if (is_transistor(kind)) {
            add(1, Type{kind[0], false}, false, [&](size_t k) { return box.node(k); });
        }
        all.has_blocks = all.has_blocks || kind == "instance";
    }
    bool is_inner_alone = true;
    for (const Call& call : cell.calls) {
        const string_view kind = kind_of(call);
        const Inside& inner = insides_[call.cell];
        if (is_transistor(kind)) {
            add(1, Type{kind[0], inner.type.is_sure}, false,
                [&](size_t k) { return k < call.nodes.size() ? call.nodes[k] : kNoId; });
        } else if (inner.count != 0) {
            add(inner.count, inner.type, inner.is_mixed, [&](size_t k) {
                return inner.ports[k] == kNoId ? kNoId : call.nodes[inner.ports[k]];
            });
            is_inner_alone = inner.is_alone;
        }
        all.has_blocks = all.has_blocks || kind.empty();
    }
    const size_t parts = device_count(cell) + cell.calls.size();
    all.is_empty = parts == 0;
    all.is_alone = all.count == 1 && parts == 1 && is_inner_alone;
    all.ports.fill(kNoId);
    if (all.count != 1 || cell.def == nullptr || cell.def->def->ports.size() > 6) return all;

    // Where its pins go out: also through the resistors and inductors of contacts and wires, to the
    // port that is nearest
    std::unordered_map<NodeId, std::vector<NodeId>> wires;
    for_each_part(cell,
                  [&](const ElementLine&, const std::vector<NodeId>& nodes, string_view kind) {
                      if ((kind != "resistor" && kind != "inductor") || nodes.size() < 2) return;
                      wires[nodes[0]].push_back(nodes[1]);
                      wires[nodes[1]].push_back(nodes[0]);
                  });
    for (size_t k = 0; k < pins.size(); ++k) {
        std::vector<NodeId> way{pins[k]};
        std::unordered_set<NodeId> seen{pins[k]};
        for (size_t at = 0; at < way.size() && all.ports[k] == kNoId; ++at) {
            all.ports[k] = port_at(circuit_, cell, way[at]);
            const auto next = wires.find(way[at]);
            if (way[at] < circuit_.shared_nodes.size() || next == wires.end()) continue;
            for (NodeId node : next->second) {
                if (seen.insert(node).second) way.push_back(node);
            }
        }
    }
    return all;
}

// Whether the only transistor in a cell has its pins where an M line has them. (Drain and source
// can stand the other way round)
bool Devices::is_in_place(const Cell& cell, const Inside& inside) const {
    const std::vector<string_view>& names =
        cell.port_names; // (`.connect` joins two ports: they have one name then)
    auto is_at = [&](size_t pin, size_t port) {
        const size_t at = inside.ports[pin];
        return at == kNoId || at == port ||
               (at < names.size() && port < names.size() &&
                equals_ignore_case(names[at], names[port]));
    };
    return inside.ports[kGate] != kNoId && is_at(kGate, kGate) && is_at(kBulk, kBulk) &&
           ((is_at(kDrain, kDrain) && is_at(kSource, kSource)) ||
            (is_at(kDrain, kSource) && is_at(kSource, kDrain)));
}

char Devices::type_of(const Cell& cell, const Inside& inside, bool has_size_here) const {
    const Looks at = looks_of(cell, has_size_here);
    const char by_supplies = by_supplies_[static_cast<size_t>(&cell - circuit_.cells.data())];
    if (inside.count == 0) return hidden_type(at, inside.is_empty, inside.has_blocks, by_supplies);
    if (!can_be_transistor(at)) return 0;
    const TransistorName name = name_of(at);
    if (inside.count > 1) { // (some PDKs make one of two: the channel and its edges)
        if (!at.is_of_kit || !at.has_usual_ports || (inside.is_mixed && name.type == 0)) return 0;
    } else {
        // A designer's own cell around a transistor can have a load in it, `.subckt amp out in vss
        // sub w=1u l=1u`: it needs more signs
        const int signs = at.has_size + at.has_usual_ports + at.is_of_kit;
        if (inside.is_alone ? signs + name.is_word < 1 : signs + (name.type != 0) < 2) return 0;
        if (!at.has_usual_ports && !is_in_place(cell, inside)) return 0;
    }
    const char type = inside.is_mixed ? 0 : inside.type.type;
    if (type != 0 && inside.type.is_sure) return type;
    if (name.is_word) return name.type;
    for (const char one : {type, name.type, by_supplies}) {
        if (one != 0) return one;
    }
    return 'n';
}

string_view Devices::kind_of(const Cell& cell, const Inside& inside, bool has_size_here) const {
    if (cell.def == nullptr) return "";
    if (const char type = type_of(cell, inside, has_size_here); type != 0) {
        return kind_of_type(type);
    }
    if (inside.count != 0 || !cell.calls.empty()) return "";
    const std::vector<Span>& ports = cell.def->def->ports;
    const string_view kind = other_device_in(cell.def->name(), ports.size());
    for (size_t k = 0; k < ports.size(); ++k) {
        if (is_out_of_place(kind, k, text_of(cell.def->file->text, ports[k]))) return "";
    }
    return kind;
}

string_view Devices::kind_of(const Cell& cell) const {
    return usual_[static_cast<size_t>(&cell - circuit_.cells.data())];
}

string_view Devices::kind_of(const Call& call) const {
    const Kinds& kinds = cells_[call.cell];
    return kinds[0] == kinds[1] ? kinds[0] : kinds[has_size(*call.line)];
}

string_view Devices::kind_of(const Device& device) const {
    static const std::vector<string> letters = [] {
        std::vector<string> all;
        for (char letter = 'a'; letter <= 'z'; ++letter) all.emplace_back(1, letter);
        return all;
    }();
    switch (device.line->kind()) {
    case RecordKind::Mosfet:
        return kind_of_type(device.model == kNoId ? 0 : models_[device.model].type);
    case RecordKind::SubcktCall: {
        if (device.model == kNoId) return "instance";
        const Missing& one = missing_[device.model];
        const Kinds& kinds = one.kinds;
        const string_view kind = one.pins != device.nodes.size()
                                     ? kind_of_missing(circuit_.models[device.model].name,
                                                       device.nodes.size(), has_size(*device.line))
                                 : kinds[0] == kinds[1] ? kinds[0]
                                                        : kinds[has_size(*device.line)];
        return kind.empty() ? "instance" : kind;
    }
    case RecordKind::Bjt: {
        if (device.model == kNoId) return "bjt";
        const ModelCard& card = circuit_.models[device.model];
        if (card.type() == ModelType::Pnp || card.type() == ModelType::Npn) {
            return card.type() == ModelType::Pnp ? "pnp" : "npn";
        }
        const string_view kind = other_device_in(card.name, 3);
        return kind == "pnp" || kind == "npn" ? kind : "bjt";
    }
    case RecordKind::Resistor: return "resistor";
    case RecordKind::Capacitor: return "capacitor";
    case RecordKind::Inductor: return "inductor";
    case RecordKind::VoltageSource: return "vsource";
    case RecordKind::CurrentSource: return "isource";
    case RecordKind::Port: return "port";
    case RecordKind::Jfet: return "jfet";
    case RecordKind::Diode: return "diode";
    default: break;
    }
    const char letter = device.name().empty() ? '?' : ascii_lower(device.name()[0]);
    return letter >= 'a' && letter <= 'z' ? string_view(letters[static_cast<size_t>(letter - 'a')])
                                          : "other";
}

} // namespace spice::view
