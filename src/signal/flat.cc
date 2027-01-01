#include "signal/flat.h"

#include <algorithm>

#include "elab/circuit_names.h"
#include "text/chars.h"
#include "text/natural_order.h"

namespace spice::signal {

using std::size_t;
using std::string;

Flat::Flat(const CellTables& tables, CellId top) : tables_(tables) {
    const Circuit& circuit = tables.circuit();
    const Cell& cell = circuit.cells[top];
    places_.push_back(Instance{top, 0, 0});
    has_inner_ = std::any_of(circuit.cells.begin(), circuit.cells.end(),
                             [](const Cell& c) { return !c.inner_nodes.empty(); });
    outer_.resize(node_count(circuit, cell));
    if (top != circuit.root_cell) {
        // (the ground and the supplies are no signals, so they do not matter here)
        std::fill_n(outer_.begin(), tables.shared() + cell.ports, true);
    } else {
        for (const PortNode& port : ports_of(circuit, top)) {
            if (port.node != kNoId) outer_[tables.net_of(top, port.node)] = true;
        }
    }
}

Place Flat::child(Place above, std::uint32_t call) {
    std::uint32_t known = 0;
    if (children_.find(key(above, call), known)) return known;
    const auto made = static_cast<Place>(places_.size());
    places_.push_back(Instance{cell(above).calls[call].cell, above, call});
    children_.insert(key(above, call), made);
    return made;
}

string Flat::path(Place at) const {
    std::vector<std::string_view> names;
    for (; at != 0; at = places_[at].above) {
        names.push_back(cell(places_[at].above).calls[places_[at].call].name());
    }
    string path;
    for (size_t k = names.size(); k-- > 0;) {
        path.append(names[k]);
        if (k > 0) path.push_back('.');
    }
    return path;
}

Net Flat::net(Place at, NodeId node) {
    const size_t shared = tables_.shared();
    for (;;) {
        node = tables_.net_of(cell_id(at), node);
        if (node < shared) {
            at = 0;
            break;
        }
        const Cell& holder = cell(at);
        const size_t place = node - shared;
        const size_t own = holder.ports + holder.nodes.size();
        if (place < holder.ports) {
            if (at == 0) break;
            const Instance& here = places_[at];
            node = cell(here.above).calls[here.call].nodes[place];
            at = here.above;
        } else if (place >= own) { // of an instance, where a line here names it
            FlatNode inner = holder.inner_nodes[place - own];
            do {
                const Call& call = cell(at).call_with(inner, &Call::first_node);
                inner -= call.first_node;
                at = child(at, call_number(at, call));
            } while (inner >= cell(at).nodes.size());
            node = static_cast<NodeId>(shared + cell(at).ports + inner);
        } else {
            break;
        }
    }
    std::uint32_t known = 0;
    if (net_of_.find(key(at, node), known)) return known;
    const auto made = static_cast<Net>(nets_.size());
    nets_.push_back(NetHome{at, node});
    net_of_.insert(key(at, node), made);
    return made;
}

Net Flat::net_at(const PinAt& pin) {
    const CellTable& here = table(pin.place);
    if (pin.line < here.devices) {
        const std::vector<NodeId>& nodes = device_at(cell(pin.place), pin.line).nodes;
        if (pin.pin < nodes.size()) return net(pin.place, nodes[pin.pin]);
        return net(pin.place, here.reads_of(pin.line)[pin.pin - nodes.size()].node);
    }
    const std::vector<NodeId>& nodes = cell(pin.place).calls[pin.line - here.devices].nodes;
    if (here.kinds[pin.line].does != Does::Cell) return net(pin.place, nodes[pin.pin]);
    if (pin.pin < tables_.shared()) return net(0, pin.pin);
    return net(pin.place, nodes[pin.pin - tables_.shared()]);
}

string Flat::name(Net net) const {
    const NetHome at = nets_[net];
    string name = path(at.home);
    if (!name.empty()) name.push_back('.');
    return name.append(node_name(tables_.circuit(), cell(at.home), at.node));
}

bool Flat::is_before(Net a, Net b) const {
    const NetHome x = nets_[a], y = nets_[b];
    if (x.home != y.home) return x.home < y.home;
    const Circuit& circuit = tables_.circuit();
    const Cell& holder = cell(x.home);
    const int order = compare_natural(node_name(circuit, holder, x.node),
                                      node_name(circuit, holder, y.node));
    return order != 0 ? order < 0 : x.node < y.node;
}

bool Flat::is_before(const PinAt& a, const PinAt& b) const {
    if (a.place != b.place) return a.place < b.place;
    if (a.line == b.line) return a.pin < b.pin;
    const auto name_of = [&](std::uint32_t line) {
        const std::uint32_t devices = table(a.place).devices;
        return line < devices ? device_at(cell(a.place), line).name()
                              : cell(a.place).calls[line - devices].name();
    };
    const int order = compare_natural(name_of(a.line), name_of(b.line));
    return order != 0 ? order < 0 : a.line < b.line;
}

bool Flat::leads_outside(Net net) const {
    const NetHome at = nets_[net];
    return at.home == 0 && outer_[at.node];
}

NodeId Flat::inner_node(const Cell& cell, FlatNode place) const {
    const std::vector<FlatNode>& inner = cell.inner_nodes;
    const auto named = std::lower_bound(inner.begin(), inner.end(), place);
    if (named == inner.end() || *named != place) return kNoId;
    const size_t first = tables_.shared() + cell.ports + cell.nodes.size();
    return static_cast<NodeId>(first + static_cast<size_t>(named - inner.begin()));
}

bool Flat::is_named_inside(Place above, std::uint32_t call) const {
    if (!has_inner_) return false;
    const Cell& made = tables_.circuit().cells[cell(above).calls[call].cell];
    FlatNode first = cell(above).calls[call].first_node;
    for (Place at = above;; at = places_[at].above) {
        const std::vector<FlatNode>& inner = cell(at).inner_nodes;
        const auto next = std::lower_bound(inner.begin(), inner.end(), first);
        if (next != inner.end() && *next < first + made.all_nodes) return true;
        if (at == 0) return false;
        first += cell(places_[at].above).calls[places_[at].call].first_node;
    }
}

} // namespace spice::signal
