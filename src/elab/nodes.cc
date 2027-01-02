// The nodes of a cell and the names in its instances, for the elaborator: the number of each node,
// what a `.connect` joins, and what an F, H or K line names.
#include <algorithm>
#include <utility>

#include "elab/elaborator.h"
#include "models/instance_nodes.h"
#include "netlist/connect.h"
#include "netlist/level_nets.h"
#include "text/chars.h"

namespace spice {

using std::string_view;

// ------------------------------------------------------------------- nodes

void Elaborator::add_shared_nodes() {
    circuit_.shared_nodes.push_back("0");
    globals_ = global_nets(path().front(), selector());
    for (string_view name : more_globals_) {
        const std::string key = node_key(name);
        if (key != "0" && globals_.net_of.emplace(key, key).second) globals_.names.push_back(name);
    }
    for (string_view name : globals_.names) {
        global_nodes_.emplace(node_key(name), static_cast<NodeId>(circuit_.shared_nodes.size()));
        circuit_.shared_nodes.push_back(name);
    }
    // The names that the top level joins to another one of them
    for (const auto& [key, net] : globals_.net_of) {
        if (net != "0") global_nodes_.emplace(key, global_nodes_.at(net));
    }
}

// The number of the node `name` of the level being read, by the rule of
// netlist/level_nets.h: its ports are in `Frame::nodes` from the start.
NodeId Elaborator::node(string_view name) {
    Frame& frame = frames_.back();
    name = frame.joins.node_of(name);
    node_key(name, key_);
    auto [known, is_new] = frame.nodes.try_emplace(key_, kGround);
    if (!is_new) return known->second;
    switch (net_kind(key_, false, globals_)) {
    case NetKind::Port:
    case NetKind::Ground: break;
    case NetKind::Global: known->second = global_nodes_.at(key_); break;
    case NetKind::Local:
        known->second = static_cast<NodeId>(circuit_.shared_nodes.size() + frame.cell.ports +
                                            frame.cell.nodes.size());
        frame.cell.nodes.push_back(name);
        break;
    }
    return known->second;
}

// Numbers the nodes of a cell and of the instances in it: its own nodes, then
// those of each call.
void Elaborator::place_nodes(Frame& frame) {
    Cell& cell = frame.cell;
    // First counted from the end of its own nodes
    FlatNode inside = 0;
    for (Call& call : cell.calls) {
        call.first_node = inside;
        inside = add_counts(inside, circuit_.cells[call.cell].all_nodes);
    }
    take_inner_nodes(frame);
    const std::size_t own = cell.nodes.size();
    for (Call& call : cell.calls) call.first_node = add_counts(call.first_node, own);
    for (FlatNode& node : cell.inner_nodes) node = add_counts(node, own);
    cell.all_nodes = add_counts(inside, own);
}

// HSPICE has one node for each full name: a line that names `Xb.vreg` is on the
// node `vreg` of the instance `Xb` (deck `node_dotted_collision`), and `Xb.p`
// with a port `p` is the node that the port joins (`port_from_outside`). The
// nodes of the cell that have such a name become its `inner_nodes`, or that
// other node of the cell.
void Elaborator::take_inner_nodes(Frame& frame) {
    Cell& cell = frame.cell;
    const auto has_dot = [](string_view name) { return name.find('.') != string_view::npos; };
    if (cell.calls.empty() || std::none_of(cell.nodes.begin(), cell.nodes.end(), has_dot)) return;
    const std::size_t first = circuit_.shared_nodes.size() + cell.ports;
    const auto number_of = [&](std::size_t place) { return static_cast<NodeId>(first + place); };
    // What each own node is: itself, another node of the cell, or one in an instance
    std::vector<PathNode> is(cell.nodes.size());
    bool has_path = false;
    for (std::size_t k = 0; k < is.size(); ++k) {
        is[k].node = number_of(k);
        if (has_dot(cell.nodes[k]) && find_inner_node(frame, cell.nodes[k], is[k])) has_path = true;
    }
    if (!has_path) return;

    // The port of a port, to the last one; each of a ring of them is the first
    std::vector<std::size_t> way;
    for (std::size_t k = 0; k < is.size(); ++k) {
        way.clear();
        std::size_t at = k;
        while (is[at].node != kNoId && is[at].node >= first && is[at].node != number_of(at)) {
            way.push_back(at);
            at = std::exchange(is[at].node, number_of(at)) - first;
        }
        const NodeId last = is[at].node == kNoId ? number_of(at) : is[at].node;
        for (std::size_t on_way : way) is[on_way].node = last;
    }

    std::vector<NodeId> number(is.size());
    std::vector<string_view> own;
    std::vector<FlatNode>& inner = cell.inner_nodes;
    for (std::size_t k = 0; k < is.size(); ++k) {
        if (is[k].node == kNoId) inner.push_back(is[k].place);
        if (is[k].node != number_of(k)) continue;
        number[k] = number_of(own.size());
        own.push_back(cell.nodes[k]);
    }
    std::sort(inner.begin(), inner.end());
    inner.erase(std::unique(inner.begin(), inner.end()), inner.end()); // (two names of one node)
    for (std::size_t k = 0; k < is.size(); ++k) {
        if (is[k].node != kNoId) continue;
        const auto place = std::lower_bound(inner.begin(), inner.end(), is[k].place);
        number[k] = number_of(own.size() + static_cast<std::size_t>(place - inner.begin()));
    }
    for (std::size_t k = 0; k < is.size(); ++k) {
        if (is[k].node == kNoId || is[k].node == number_of(k)) continue;
        number[k] = is[k].node < first ? is[k].node : number[is[k].node - first];
    }

    const auto renumber = [&](NodeId& node) {
        if (node >= first) node = number[node - first];
    };
    const auto renumber_all = [&](std::vector<NodeId>& nodes) {
        for (NodeId& node : nodes) renumber(node);
    };
    for (Call& call : cell.calls) renumber_all(call.nodes);
    for_each_list(cell, [&](auto& list) {
        for (auto& device : list) renumber_all(device.nodes);
    });
    for (StartVoltage& given : cell.start_voltages) renumber(given.node);
    cell.nodes = std::move(own);
}

// The node `found` of the cell that `call` calls, as a node of the cell that
// holds the line
Elaborator::PathNode Elaborator::seen_from_above(const Call& call, PathNode found) const {
    if (found.node != kNoId) {
        const std::size_t shared = circuit_.shared_nodes.size();
        if (found.node < shared) return found;
        const Cell& cell = circuit_.cells[call.cell];
        std::size_t place = found.node - shared;
        if (place < cell.ports) return PathNode{call.nodes[place], 0};
        place -= cell.ports;
        const std::size_t own = cell.nodes.size();
        found.place = place < own ? place : cell.inner_nodes[place - own];
    }
    return PathNode{kNoId, add_counts(found.place, call.first_node)};
}

// ------------------------------------------------------- names in instances

const NameTable& Elaborator::calls_of(Frame& frame) {
    const std::vector<Call>& calls = frame.cell.calls;
    if (!frame.calls.is_made()) frame.calls = NameTable(calls.size(), line_names(calls));
    return frame.calls;
}

// The node `path` of an instance in the cell of `frame`
bool Elaborator::find_inner_node(Frame& frame, string_view path, PathNode& found) {
    Way way;
    NodeId node = kGround;
    if (!cell_names_.find_node(frame.cell, calls_of(frame), path, way, node)) return false;
    found = PathNode{node, 0};
    for (std::size_t k = way.size(); k-- > 0;) found = seen_from_above(*way[k], found);
    return true;
}

// The inductor `path` of an instance in the cell of `frame`
bool Elaborator::find_inner_inductor(Frame& frame, string_view path, FlatInductor& found) {
    Way way;
    const Device* device = cell_names_.find_device(frame.cell, calls_of(frame), path, way);
    if (device == nullptr || device->line->kind() != RecordKind::Inductor) return false;
    const std::vector<PassiveDevice>& inductors = circuit_.cells[way.back()->cell].inductors;
    found = static_cast<FlatInductor>(static_cast<const PassiveDevice*>(device) -
                                      inductors.data());
    for (const Call* call : way) found = add_counts(found, call->first_inductor);
    return true;
}

// The joins of the `.connect` statements of the level just entered, with their
// problems.
void Elaborator::connect() {
    const std::vector<const Item<Connect>*> statements = connects_of(path().back());
    if (statements.empty()) return;
    ConnectJoins joins = instance_joins(statements, path(), selector());
    for (const ConnectProblem& problem : joins.problems) {
        connect_problem(problem, *statements[problem.statement]);
    }
    frames_.back().joins = std::move(joins);
}

void Elaborator::connect_problem(const ConnectProblem& problem, const Item<Connect>& statement) {
    const std::string text = "`.connect " + std::string(statement.text(statement->node1)) + " " +
                             std::string(statement.text(statement->node2)) + "`";
    const auto add = [&](bool is_error, const std::string& message) {
        statement_problem(Kind::Connect, is_error, statement.file, statement->node1,
                          text + message);
    };
    switch (problem.kind) {
    case ConnectProblem::Kind::SameNode:
        add(false, " names one node twice: it joins nothing");
        break;
    case ConnectProblem::Kind::TwoPorts:
        add(true, " joins two ports of subckt " + ticked(path().back().def->name()) +
                      ": HSPICE rejects the definition");
        break;
    case ConnectProblem::Kind::Hierarchical:
        add(false, ": " + ticked(problem.node) +
                       " names a node of another level, which HSPICE does not allow; it is read "
                       "as a node of this level");
        break;
    case ConnectProblem::Kind::Unused:
        add(false, ": no line of this level uses the node " + ticked(problem.node) +
                       ", so HSPICE ignores the statement");
        break;
    case ConnectProblem::Kind::GroundReplaced:
        add(true, " joins the ground to the net " + ticked(problem.node) +
                      ", which keeps that name: HSPICE rejects the deck; the net is read as the "
                      "ground");
        break;
    }
}

// The V sources that the F and H lines name: of the level, also one that comes later
void Elaborator::bind_sources(Cell& cell) {
    if (cell.controlled_sources.empty()) return;
    const auto names = line_names(cell.voltage_sources);
    const NameTable sources(cell.voltage_sources.size(), names);
    for (ControlledSourceDevice& device : cell.controlled_sources) {
        const ControlledSource& line = device.line->controlled_source();
        if (line.by_nodes()) continue;
        for (Span written : line.inputs) {
            const string_view name = device.line->text(written);
            const std::uint32_t place = sources.find(name, names);
            device.sources.push_back(place != NameTable::kNone ? place : kNoId);
            if (place == NameTable::kNone) {
                error(Kind::MissingDevice, *device.line,
                      "no voltage source " + ticked(name) + " at its level");
            }
        }
    }
}

// Counts the inductors of the cell and of its instances, and finds those that the K lines name.
void Elaborator::bind_inductors(Frame& frame) {
    Cell& cell = frame.cell;
    cell.all_inductors = cell.inductors.size();
    for (Call& call : cell.calls) {
        call.first_inductor = cell.all_inductors;
        cell.all_inductors =
            add_counts(cell.all_inductors, circuit_.cells[call.cell].all_inductors);
    }
    if (cell.mutual_inductors.empty()) return;
    const auto names = line_names(cell.inductors);
    const NameTable inductors(cell.inductors.size(), names);
    for (MutualInductorDevice& device : cell.mutual_inductors) {
        const MutualInductor& written = device.line->mutual_inductor();
        for (Span name : written.inductors) {
            const string_view text = device.line->text(name);
            const std::uint32_t place = inductors.find(text, names);
            FlatInductor& inductor = device.inductors.emplace_back(kNoInductor);
            if (place != NameTable::kNone) {
                inductor = place;
            } else if (!find_inner_inductor(frame, text, inductor)) {
                error(Kind::MissingDevice, *device.line,
                      "no inductor " + ticked(text) + " at its level");
            }
        }
    }
}

} // namespace spice
