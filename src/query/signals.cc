#include "query/signals.h"

#include <algorithm>
#include <cstddef>
#include <unordered_map>
#include <utility>

#include "query/element.h"
#include "query/net_info.h"
#include "query/paths.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using signal::Does;
using signal::Net;
using signal::PinAt;
using signal::Place;
using std::size_t;
using std::string;
using std::string_view;

constexpr size_t kMostNames = 8; // that a caveat lists

string with_path(const string& path, string_view name) {
    return path.empty() ? name_key(name) : path + "." + name_key(name);
}

// `nch` of the bin `nch.3`
string_view without_bin(string_view model) {
    const size_t dot = model.rfind('.');
    if (dot == string_view::npos || dot == 0 || dot + 1 == model.size()) return model;
    const bool is_bin = std::all_of(model.begin() + static_cast<std::ptrdiff_t>(dot) + 1,
                                    model.end(), is_ascii_digit);
    return is_bin ? model.substr(0, dot) : model;
}

// What a name says that a device is
string word_of(const signal::DeviceKind& kind) {
    switch (kind.does) {
    case Does::Switch:
        if (kind.type == 0) return "a transistor, N or P is not known";
        return kind.type == 'n' ? "N transistor" : "P transistor";
    case Does::Join: return "resistor or inductor";
    case Does::Couple: return "capacitor";
    case Does::Clamp: return "diode";
    default: return string();
    }
}

} // namespace

// ------------------------------------------------------------- of the circuit

Signals::Signals(const Session& session)
    : session_(session), files_(files_of(session)), names_(session.circuit()),
      blocks_(session.circuit(), joined_nodes(session.circuit(), files_)), port_roles_(blocks_) {
    find_caveats();
}

Signals::Files Signals::files_of(const Session& session) {
    Files files;
    const Circuit& circuit = session.circuit();
    session.with_dspf([&](dspf::DspfFiles& all) {
        if (all.included().empty()) return;
        for (const Cell& cell : circuit.cells) {
            const auto own = all.included_in(cell.def);
            files.push_back(own.empty() ? nullptr : own.front());
        }
    });
    return files;
}

std::vector<std::vector<NodeId>> Signals::joined_nodes(const Circuit& circuit,
                                                       const Files& files) {
    std::vector<std::vector<NodeId>> joined(files.empty() ? 0 : circuit.cells.size());
    const size_t shared = circuit.shared_nodes.size();
    for (size_t id = 0; id < joined.size(); ++id) {
        if (files[id] == nullptr) continue;
        const Cell& cell = circuit.cells[id];
        const auto nodes = static_cast<NodeId>(shared + cell.ports + cell.nodes.size());
        std::vector<NodeId>& net_of = joined[id];
        // By block: the node with its name, else its first one
        std::unordered_map<std::uint32_t, NodeId> stands;
        std::vector<std::uint32_t> block_of(nodes, kNoId);
        for (auto node = static_cast<NodeId>(shared); node < nodes; ++node) {
            const string_view name = node_name(circuit, cell, node);
            std::uint32_t block = 0;
            if (!files[id]->first_block_of(name, block)) continue;
            block_of[node] = block;
            const auto [known, is_new] = stands.try_emplace(block, node);
            if (!is_new && same_name(name, files[id]->block(block).net.name)) known->second = node;
        }
        for (NodeId node = 0; node < nodes; ++node) {
            net_of.push_back(block_of[node] == kNoId ? node : stands[block_of[node]]);
        }
    }
    return joined;
}

string_view Signals::dspf_net(CellId id, NodeId node) const {
    std::uint32_t block = 0;
    if (files_.empty() || files_[id] == nullptr || node < circuit().shared_nodes.size()) return {};
    const Cell& cell = circuit().cells[id];
    if (!files_[id]->first_block_of(node_name(circuit(), cell, node), block)) return {};
    return files_[id]->block(block).net.name;
}

// --------------------------------------------------------- the lines of a cell

string Signals::line_name(CellId id, std::uint32_t line) const {
    const std::uint32_t devices = tables()[id].devices;
    const Cell& cell = circuit().cells[id];
    return name_key(line < devices ? device_at(cell, line).name()
                                   : cell.calls[line - devices].name());
}

string Signals::kind_of(CellId id, std::uint32_t line) const {
    const signal::CellTable& table = tables()[id];
    return kind_name(table.kinds[line].line,
                     line < table.devices ? device_at(circuit().cells[id], line).name() : "x");
}

string Signals::model_of(CellId id, std::uint32_t line) const {
    const std::uint32_t devices = tables()[id].devices;
    const Cell& cell = circuit().cells[id];
    if (line >= devices) return def_name(circuit().cells[cell.calls[line - devices].cell].def);
    const std::uint32_t model = device_at(cell, line).model;
    return model == kNoId ? string() : string(without_bin(circuit().models[model].name));
}

string Signals::pin_name(CellId id, std::uint32_t line, std::uint32_t pin) const {
    const signal::CellTable& table = tables()[id];
    const Cell& cell = circuit().cells[id];
    const signal::DeviceKind& kind = table.kinds[line];
    if (line >= table.devices) {
        const Cell& called = circuit().cells[cell.calls[line - table.devices].cell];
        // (of a cell that is one device the pins are its ports, of another one nodes in it)
        const size_t first = kind.does == Does::Cell ? 0 : tables().shared();
        return name_key(node_name(circuit(), called, static_cast<NodeId>(first + pin)));
    }
    const Device& device = device_at(cell, line);
    if (pin >= device.nodes.size()) { // its value reads the net: `value`, `value2`, ...
        const size_t number = pin - device.nodes.size() + 1;
        return number == 1 ? "value" : "value" + std::to_string(number);
    }
    if (device.line->kind() == RecordKind::SubcktCall) {
        const string_view terminal = signal::terminal_name(kind, pin);
        if (!terminal.empty()) return string(terminal);
        if (kind.does != Does::Unknown && device.nodes.size() == 2) return std::to_string(pin + 1);
    }
    return pin_role(*device.line, pin, device.nodes.size(), nullptr);
}

// ------------------------------------------------------------- the caveats

void Signals::find_caveats() {
    if (session_.root_kind() == RootKind::None) {
        caveats_.push_back("the deck has definitions alone: load it with `top` set to a subckt "
                           "name to ask about the nets of that subckt");
    }
    size_t hidden = 0;
    for (const ElabProblem& problem : circuit().problems) {
        using Kind = ElabProblem::Kind;
        const bool hides = problem.kind == Kind::ParserError || problem.kind == Kind::PortCount ||
                           problem.kind == Kind::Cycle || problem.kind == Kind::TooDeep ||
                           problem.kind == Kind::NodeCount || problem.kind == Kind::TooLarge;
        if (hides && problem.count > 0) hidden += problem.lines;
    }
    if (hidden > 0) {
        caveats_.push_back("the circuit is without " +
                           counted(hidden, "line that has an error", "lines that have an error") +
                           " (query `diagnostics`): a signal can go on there");
    }
    add_named_kinds();
    add_wires();
    if (const size_t n = session_.netlist().alters.size()) {
        caveats_.push_back("the answer is for the first run: the deck has " +
                           counted(n, "`.alter` block", "`.alter` blocks"));
    }
}

// The devices whose subckt or card the deck does not have
void Signals::add_named_kinds() {
    std::vector<bool> is_known(circuit().models.size(), false);
    std::vector<string> named;
    for (size_t id = 0; id < circuit().cells.size(); ++id) {
        const Cell& cell = circuit().cells[id];
        const signal::CellTable& table = tables()[static_cast<CellId>(id)];
        size_t line = 0;
        for_each_list(cell, [&](const auto& list) {
            for (const Device& device : list) {
                const signal::DeviceKind& kind = table.kinds[line++];
                if (device.model == kNoId || is_known[device.model]) continue;
                is_known[device.model] = true;
                const spice::ModelCard& model = circuit().models[device.model];
                const string word = model.card == nullptr ? word_of(kind) : string();
                if (!word.empty()) named.push_back(ticked(model.name) + " (" + word + ")");
            }
        });
    }
    if (named.empty()) return;
    caveats_.push_back("the deck has no subckt and no card of " + capped_list(named, kMostNames) +
                       ": what they are is read from their names");
}

// The resistors and the capacitors that an extraction wrote
void Signals::add_wires() {
    size_t resistors = 0, capacitors = 0;
    std::vector<string> cells;
    for (size_t id = 0; id < circuit().cells.size(); ++id) {
        const signal::Wires& wires = tables().wires(static_cast<CellId>(id));
        if (wires.resistors + wires.capacitors == 0) continue;
        resistors += wires.resistors;
        capacitors += wires.capacitors;
        cells.push_back(ticked(def_name(circuit().cells[id].def)));
    }
    if (cells.empty()) return;
    const string of_resistors = counted(resistors, "resistor", "resistors") + " below 1 kOhm";
    const string of_capacitors = counted(capacitors, "capacitor", "capacitors");
    string text = "in " + capped_list(cells, kMostNames) + " ";
    if (capacitors == 0) {
        text += of_resistors + " are read as wires of an extraction: the nodes that they join are "
                               "one net";
    } else if (resistors == 0) {
        text += of_capacitors + " are read as those of wires, from an extraction: no signal goes "
                                "through them";
    } else {
        text += of_resistors + " and " + of_capacitors +
                " are read as wires of an extraction: the nodes that the resistors join are one "
                "net, and no signal goes through the capacitors";
    }
    caveats_.push_back(std::move(text));
}

// ------------------------------------------------------------ of one question

Place SignalQuestion::place_at(Place from, const Way& way) {
    for (const Call* call : way) from = flat_.child(from, flat_.call_number(from, *call));
    return from;
}

bool SignalQuestion::find_instance(string_view path, Place& at, QueryError& error) {
    Way way;
    if (!find_way(signals_.session(), path, way, error)) return false;
    at = place_at(0, way);
    return true;
}

bool SignalQuestion::find_net(string_view scope_path, Place scope, string_view name, Net& net,
                              std::vector<string>& notes, QueryError& error) {
    if (find_in(scope_path, scope, name, net, notes, error)) return true;
    if (scope == 0) return false;
    QueryError from_root;
    if (!find_in("", 0, name, net, notes, from_root)) {
        // (`x1.x2.n`, with `x1.x2` at the root: that it has no `n` says more than that `x1` is not
        // here)
        if (error.what == "element" && from_root.what != "element") error = from_root;
        return false;
    }
    string here;
    for (const NodeId node : nodes_in(scope, net)) {
        here += (here.empty() ? "" : " and ") +
                ticked(name_key(node_name(signals_.circuit(), flat_.cell(scope), node)));
    }
    notes.push_back(ticked(trim(name)) + " is read as a full name from the root: " +
                    (here.empty() ? "the net does not go into " : "it is " + here + " in ") +
                    ticked(path_of(scope)));
    return true;
}

bool SignalQuestion::find_in(string_view scope_path, Place scope, string_view name, Net& net,
                             std::vector<string>& notes, QueryError& error) {
    const string_view asked = trim(name);
    if (asked.empty()) return bad_argument(error, "the net name is empty");
    CircuitNames& names = signals_.names();
    const CellId id = flat_.cell_id(scope);
    Place at = scope;
    Way way;
    // (First in the instance itself: a port can have the name of the ground or of a `.global` net.)
    NodeId node = names.node_in(id, is_ground_name(asked) ? "0" : asked);
    if (node == kNoId && names.find_node(id, asked, way, node)) at = place_at(scope, way);
    if (node == kNoId && !find_written(scope_path, asked, at, node, notes, error)) return false;
    net = flat_.net(at, node);
    const NodeId stands = signals_.tables().net_of(flat_.cell_id(at), node);
    if (stands != node && signals_.dspf_net(flat_.cell_id(at), node).empty()) {
        notes.push_back(ticked(asked) + " is one net with " + ticked(name_of(net)) +
                        ": a wire joins them (a source of 0 V, or a resistor of an extraction)");
    }
    return true;
}

// A net that only the DSPF files name, or none: then `error` has the names that are close
bool SignalQuestion::find_written(string_view scope_path, string_view name, Place& at,
                                  NodeId& node, std::vector<string>& notes, QueryError& error) {
    const Session& session = signals_.session();
    string path;
    std::vector<string> nodes;
    const bool is_found = session.with_readers([&](Readers& readers) {
        NetQuestion question(session, readers);
        AskedNet asked;
        if (!find_asked_net(question, scope_path, name, NetView::Logical, asked, error)) {
            return false;
        }
        path = asked.chain.end().name;
        nodes = asked.found.net.nodes;
        nodes.push_back(asked.found.key);
        append(notes, asked.notes);
        return true;
    });
    if (!is_found || !find_instance(path, at, error)) return false;
    for (const string& key : nodes) {
        node = signals_.names().node_in(flat_.cell_id(at), key);
        if (node != kNoId) return true;
    }
    return bad_argument(error, "no device of the circuit is on " + ticked(name));
}

std::vector<NodeId> SignalQuestion::nodes_in(Place at, Net net) {
    const signal::CellTables& tables = signals_.tables();
    const Cell& cell = flat_.cell(at);
    const size_t shared = tables.shared();
    std::vector<NodeId> nodes;
    const auto add = [&](NodeId node) {
        node = tables.net_of(flat_.cell_id(at), node);
        if (std::find(nodes.begin(), nodes.end(), node) == nodes.end()) nodes.push_back(node);
    };
    if (flat_.home(net) == at || flat_.node(net) < shared) add(flat_.node(net));
    const size_t inner = shared + cell.ports + cell.nodes.size();
    for (size_t k = 0; k < cell.ports + cell.inner_nodes.size(); ++k) {
        const auto node = static_cast<NodeId>(k < cell.ports ? shared + k : inner + k - cell.ports);
        if (flat_.net(at, node) == net) add(node);
    }
    return nodes;
}

bool SignalQuestion::is_in(Place at, Place above) const {
    while (at != above && at != 0) at = flat_.above(at);
    return at == above;
}

std::vector<string> SignalQuestion::other_names(Net net) const {
    const Place home = flat_.home(net);
    const std::vector<NodeId>& net_of = signals_.tables().wires(flat_.cell_id(home)).net_of;
    const string path = path_of(home), shown = name_of(net);
    std::vector<string> names;
    for (NodeId node = 0; node < net_of.size(); ++node) {
        if (net_of[node] != flat_.node(net)) continue;
        string name = with_path(path, node_name(signals_.circuit(), flat_.cell(home), node));
        if (name != shown) names.push_back(std::move(name));
    }
    return names;
}

string SignalQuestion::path_of(Place at) const { return name_key(flat_.path(at)); }

string SignalQuestion::name_of(Net net) const {
    const Place home = flat_.home(net);
    const string_view block = signals_.dspf_net(flat_.cell_id(home), flat_.node(net));
    return block.empty() ? name_key(flat_.name(net)) : with_path(path_of(home), block);
}

string SignalQuestion::local_name(Place at, NodeId node) {
    const Circuit& circuit = signals_.circuit();
    const Cell& cell = flat_.cell(at);
    if (node >= circuit.shared_nodes.size() + cell.ports + cell.nodes.size()) {
        // (of an instance: `xb.vreg`)
        const string path = path_of(at), name = name_of(flat_.net(at, node));
        return path.empty() ? name : name.substr(path.size() + 1);
    }
    // In an extraction a node is a piece of a net. Else what joins two nets is a source of 0 V, and
    // it has them as they are written.
    const CellId id = flat_.cell_id(at);
    if (signals_.tables().wires(id).has_pieces) node = signals_.tables().net_of(id, node);
    const string_view block = signals_.dspf_net(flat_.cell_id(at), node);
    return name_key(block.empty() ? node_name(circuit, cell, node) : block);
}

string SignalQuestion::outer_name(Place at, NodeId node) {
    const signal::CellTables& tables = signals_.tables();
    const size_t shared = tables.shared();
    for (;;) {
        if (tables.wires(flat_.cell_id(at)).has_pieces) node = tables.net_of(flat_.cell_id(at), node);
        if (at == 0 || node < shared || node >= shared + flat_.cell(at).ports) break;
        const Place above = flat_.above(at);
        node = flat_.cell(above).calls[flat_.call(at)].nodes[node - shared];
        at = above;
    }
    return node < shared ? local_name(at, node) : with_path(path_of(at), local_name(at, node));
}

bool SignalQuestion::is_of_cell(const PinAt& pin) const {
    return flat_.table(pin.place).kinds[pin.line].does == Does::Cell;
}

string SignalQuestion::line_path(const PinAt& pin) const {
    return with_path(path_of(pin.place), line_name(pin));
}

string SignalQuestion::name_of(const PinAt& pin) const {
    return line_path(pin) + "." + pin_name(pin);
}

} // namespace spice::query
