#include "query/signals.h"

#include <algorithm>
#include <cstddef>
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

string with_path(const string& path, const string& name) {
    return path.empty() ? name : path + "." + name;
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

Signals::Signals(const Session& session, bool has_meters)
    : session_(session), net_names_(session), names_(session.circuit()),
      blocks_(session.circuit(), net_names_.joined_nodes(), has_meters), port_roles_(blocks_) {
    net_names_.read_pieces(blocks_.tables(), names_);
    find_caveats();
}

// --------------------------------------------------------- the lines of a cell

string Signals::shown(string_view name) const {
    return session_.options().as_written ? string(name) : name_key(name);
}

string Signals::line_name(CellId id, std::uint32_t line) const {
    const std::uint32_t devices = tables()[id].devices;
    const Cell& cell = circuit().cells[id];
    return shown(line < devices ? device_at(cell, line).name() : cell.calls[line - devices].name());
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
        return shown(node_name(circuit(), called, static_cast<NodeId>(first + pin)));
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
    std::vector<string> cells; // (those that call the cell of a net, and not this one)
    for (size_t id = 0; id < circuit().cells.size(); ++id) {
        const signal::Wires& wires = tables().wires(static_cast<CellId>(id));
        resistors += wires.resistors;
        capacitors += wires.capacitors;
        const std::vector<Call>& calls = circuit().cells[id].calls;
        const bool has_wires = wires.resistors + wires.capacitors > 0 ||
                               std::any_of(calls.begin(), calls.end(), [&](const Call& call) {
                                   return tables().wires(call.cell).is_net;
                               });
        if (has_wires && !wires.is_net) cells.push_back(ticked(def_name(circuit().cells[id].def)));
    }
    if (resistors + capacitors == 0) return;
    const string in_cells = cells.empty() ? "" : "in " + capped_list(cells, kMostNames) + " ";
    const string of_resistors = counted(resistors, "resistor", "resistors") + " below 1 kOhm ";
    const string of_capacitors = counted(capacitors, "capacitor", "capacitors") + " ";
    string text;
    if (capacitors == 0) {
        text = of_resistors + in_cells +
               "are read as wires of an extraction: the nodes that they join are one net";
    } else if (resistors == 0) {
        text = of_capacitors + in_cells +
               "are read as those of wires, from an extraction: no signal goes through them";
    } else {
        text = of_resistors + "and " + of_capacitors + in_cells +
               "are read as wires of an extraction: the nodes that the resistors join are one net, "
               "and no signal goes through the capacitors";
    }
    caveats_.push_back(std::move(text));
    const NetNames::Piece& piece = net_names_.first_piece();
    if (piece.net.empty()) return;
    caveats_.push_back("a net that the extraction cut has the name that is in those of its "
                       "pieces: " +
                       ticked(shown(piece.net)) + " of " + ticked(shown(piece.node)) +
                       " (`net_summary` lists the pieces of a net)");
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
                ticked(signals_.shown(node_name(signals_.circuit(), flat_.cell(scope), node)));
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
    if (node == kNoId) find_in_pieces(asked, at, node);
    if (node == kNoId && !find_written(scope_path, asked, at, node, notes, error)) return false;
    net = flat_.net(at, node);
    const NodeId stands = signals_.tables().net_of(flat_.cell_id(at), node);
    if (stands != node && signals_.net_names().of(flat_.cell_id(at), node).empty()) {
        notes.push_back(ticked(asked) + " is one net with " + ticked(name_of(net)) +
                        ": a wire joins them (a source of 0 V, or a resistor of an extraction)");
    }
    return true;
}

// A net that has its name from its pieces (query/net_names.h), here or in an instance below
void SignalQuestion::find_in_pieces(string_view path, Place& at, NodeId& node) {
    for (size_t rest = path.size() + 1; rest > 0 && node == kNoId;) {
        const size_t dot = rest < 2 ? string_view::npos : path.rfind('.', rest - 2);
        rest = dot == string_view::npos ? 0 : dot + 1;
        Way way;
        const string_view above = path.substr(0, rest == 0 ? 0 : dot);
        if (!signals_.names().find_instance(flat_.cell_id(at), above, way)) continue;
        const Place below = place_at(at, way);
        node = signals_.net_names().find(flat_.cell_id(below), path.substr(rest));
        if (node != kNoId) at = below;
    }
}

// A net that only the DSPF files name, or none: then `error` has the names that are close
bool SignalQuestion::find_written(string_view scope_path, string_view name, Place& at, NodeId& node,
                                  std::vector<string>& notes, QueryError& error) {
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

std::vector<SignalQuestion::Level> SignalQuestion::levels_in(Net net, Place scope) {
    if (!is_in(flat_.home(net), scope)) return {Level{scope, nodes_in(scope, net)}};
    std::vector<Level> levels;
    flat_.for_each_level(net, [&](Place at, NodeId node) {
        if (is_in(at, scope)) levels.push_back(Level{at, {node}});
    });
    return levels;
}

bool SignalQuestion::is_in(Place at, Place above) const {
    while (at != above && at != 0) at = flat_.above(at);
    return at == above;
}

std::vector<string> SignalQuestion::other_names(Net net) const {
    const Place home = flat_.home(net);
    const Cell& cell = flat_.cell(home);
    const std::vector<NodeId>& net_of = signals_.tables().wires(flat_.cell_id(home)).net_of;
    const string path = path_of(home), shown = name_of(net);
    // (The nodes in its instances, which come last, have names of their own there.)
    const size_t own = signals_.tables().shared() + cell.ports + cell.nodes.size();
    std::vector<string> names;
    for (NodeId node = 0; node < std::min(own, net_of.size()); ++node) {
        if (net_of[node] != flat_.node(net)) continue;
        string name = signals_.shown(node_name(signals_.circuit(), cell, node));
        if (node >= signals_.tables().shared()) name = with_path(path, name);
        if (name != shown) names.push_back(std::move(name));
    }
    return names;
}

string SignalQuestion::path_of(Place at) const {
    const string& root = signals_.session().root_name();
    if (at == 0) return root;
    return with_path(root, signals_.shown(flat_.path(at)));
}

string SignalQuestion::name_of(Net net) const {
    const Place home = flat_.home(net);
    const string_view own = signals_.net_names().of(flat_.cell_id(home), flat_.node(net));
    if (!own.empty()) return with_path(path_of(home), signals_.shown(own));
    const string name = signals_.shown(flat_.name(net));
    const bool is_shared = flat_.node(net) < signals_.tables().shared();
    return is_shared ? name : with_path(signals_.session().root_name(), name);
}

string SignalQuestion::local_name(Place at, NodeId node) {
    const Circuit& circuit = signals_.circuit();
    const Cell& cell = flat_.cell(at);
    if (node >= circuit.shared_nodes.size() + cell.ports + cell.nodes.size()) {
        // (of an instance: `xb.vreg`)
        const string path = path_of(at), name = name_of(flat_.net(at, node));
        // (A wire in there can join it to a port that leads out of this instance: then the net has
        // its full name.)
        const bool is_here = name.size() > path.size() && name.compare(0, path.size(), path) == 0 &&
                             name[path.size()] == '.';
        return path.empty() || !is_here ? name : name.substr(path.size() + 1);
    }
    // In an extraction a node is a piece of a net. Else what joins two nets is a source of 0 V, and
    // it has them as they are written.
    const CellId id = flat_.cell_id(at);
    if (signals_.tables().wires(id).has_pieces) node = signals_.tables().net_of(id, node);
    const string_view own = signals_.net_names().of(id, node);
    return signals_.shown(own.empty() ? node_name(circuit, cell, node) : own);
}

string SignalQuestion::outer_name(Place at, NodeId node) {
    const signal::CellTables& tables = signals_.tables();
    const size_t shared = tables.shared();
    for (;;) {
        const CellId id = flat_.cell_id(at);
        if (tables.wires(id).has_pieces) node = tables.net_of(id, node);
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
