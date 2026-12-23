#include "elab/elaborator.h"

#include <algorithm>
#include <utility>

#include "elab/analysis_plans.h"
#include "elab/value_checks.h"
#include "hier/instance.h"
#include "netlist/level_walk.h"
#include "text/chars.h"
#include "text/digest.h"
#include "text/name_set.h"
#include "text/number_text.h"

namespace spice {

namespace {

using std::string_view;

std::string quoted(string_view text) {
    std::string out = "`";
    out.append(text).push_back('`');
    return out;
}

// ---- the contents of a cell: all that the circuit keeps of its lines, but
// for what follows from them (the devices that an F, H or K line names)

void add(Digest& digest, const std::vector<NodeId>& nodes) {
    digest.add(nodes.size());
    for (NodeId node : nodes) digest.add(node);
}

void add(Digest& digest, const Device& device) {
    digest.add_pointer(device.line);
    digest.add(device.model);
    digest.add(bits_of(device.m));
    add(digest, device.nodes);
    digest.add(device.params.size());
    for (const Param& param : device.params) {
        // (the same text of the line, or the same name of a place)
        digest.add_pointer(param.name.data());
        digest.add(bits_of(param.value));
    }
    digest.add(device.expressions.size());
    for (const Expression& expression : device.expressions) {
        digest.add_pointer(expression.name.data());
        digest.add(expression.text);
    }
}

void add(Digest& digest, const std::vector<double>& values) {
    digest.add(values.size());
    for (double value : values) digest.add(bits_of(value));
}

const Device& base(const Device& device) { return device; }

void add(Digest& digest, const PassiveDevice& device) {
    add(digest, base(device));
    digest.add(device.has_value ? 1 : 0);
    digest.add(bits_of(device.value));
}

void add(Digest& digest, const SourceDevice& device) {
    add(digest, base(device));
    digest.add(device.has_dc ? 1 : 0);
    digest.add(bits_of(device.dc));
    digest.add(device.has_ac ? 1 : 0);
    digest.add(bits_of(device.ac_mag));
    digest.add(bits_of(device.ac_phase));
    add(digest, device.function_values);
}

void add(Digest& digest, const MosfetDevice& device) {
    add(digest, base(device));
    digest.add(bits_of(device.l));
    digest.add(bits_of(device.w));
    digest.add(bits_of(device.nf));
}

void add(Digest& digest, const ControlledSourceDevice& device) {
    add(digest, base(device));
    add(digest, device.values);
}

void add(Digest& digest, const MutualInductorDevice& device) {
    add(digest, base(device));
    digest.add(bits_of(device.coupling));
}

Digest contents(const Cell& cell, const std::vector<ElabProblem>& problems) {
    Digest digest;
    digest.add(cell.nodes.size());
    for (string_view name : cell.nodes) digest.add(name);
    for (const Call& call : cell.calls) {
        // (the walk adds the line and the cell)
        digest.add(bits_of(call.m));
        add(digest, call.nodes);
    }
    for_each_list(cell, [&](const auto& list) {
        digest.add(list.size());
        for (const auto& device : list) add(digest, device);
    });
    digest.add(cell.start_voltages.size());
    for (const StartVoltage& given : cell.start_voltages) {
        digest.add_pointer(given.line);
        digest.add(given.node);
        digest.add(bits_of(given.value));
    }
    for (const ElabProblem& problem : problems) {
        digest.add(problem.path);
        digest.add(problem.message);
    }
    return digest;
}

// Whether HSPICE reads voltages and currents in the value (golden
// `rcl_output_var`)
bool takes_expression(RecordKind kind, const ElementValue& value) {
    switch (kind) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor:
    case RecordKind::OtherElement: return true;
    case RecordKind::ControlledSource: return value.form == ElementValue::Form::Key;
    default: return false;
    }
}

// The place of each device of `list` by its `name_key`; of a name given twice,
// the last one
template <class T>
std::unordered_map<std::string, std::uint32_t> places(const std::vector<T>& list) {
    std::unordered_map<std::string, std::uint32_t> places;
    for (std::size_t k = 0; k < list.size(); ++k) {
        places[name_key(list[k].name())] = static_cast<std::uint32_t>(k);
    }
    return places;
}

// Whether `find(call, name)` is true for a reading of `path` as an instance of `cell` and a
// name in it. The name of the instance ends at any `.` of the path, since it can hold one.
// `calls`: the `places` of the calls.
template <class F>
bool in_an_instance(const Cell& cell, const std::unordered_map<std::string, std::uint32_t>& calls,
                    string_view path, F find) {
    for (std::size_t dot = 0; (dot = path.find('.', dot)) != string_view::npos; ++dot) {
        const auto place = calls.find(name_key(path.substr(0, dot)));
        if (place == calls.end()) continue;
        if (find(cell.calls[place->second], path.substr(dot + 1))) return true;
    }
    return false;
}

} // namespace

Elaborator::Elaborator(const Netlist& netlist, const ElabOptions& options, Circuit& circuit)
    : CellWalk(netlist, /*values=*/true, options.share_cells, options.point), netlist_(netlist),
      circuit_(circuit), max_lines_(options.max_lines) {
    circuit_ = Circuit();
    for_each_level(netlist.top, [&](const Level& level) { max_lines_ += level.elements.size(); });
    EvalResult temper = top().scope.get("temper");
    if (temper.ok) circuit_.temperature = temper.value;
    circuit_.nominal_temperature = top().tnom;
    read_named_voltages();
}

// ------------------------------------------------------------------- cells

void Elaborator::enter() {
    const bool is_root = frames_.empty();
    frames_.emplace_back();
    Frame& frame = frames_.back();
    frame.number = levels_++;
    frame.cell.def = path().back().def;
    cards_.resize(path().size());
    if (is_root) add_shared_nodes();
    connect();
    if (is_root) {
        for (string_view port : port_names(frame.cell.def)) (void)node(port);
        return;
    }
    const std::vector<Span>& ports = frame.cell.def->def->ports;
    frame.cell.ports = static_cast<std::uint32_t>(ports.size());
    frame.nodes.reserve(2 * ports.size());
    for (std::size_t k = 0; k < ports.size(); ++k) {
        // Of two ports on one net, the first is its node.
        node_key(frame.joins.node_of(text_of(frame.cell.def->file->text, ports[k])), key_);
        frame.nodes.emplace(key_, static_cast<NodeId>(circuit_.shared_nodes.size() + k));
    }
}

void Elaborator::subckt_line(const ElementLine& line, const SubcktDef*) {
    (void)one_more_line(line);
}

void Elaborator::called(const ElementLine& line, CellId id) {
    Call call;
    call.line = &line;
    call.cell = id;
    call.m = multiplier(line);
    const std::vector<Span>& nodes = line.subckt_call().nodes;
    call.nodes.reserve(nodes.size());
    for (Span name : nodes) call.nodes.push_back(node(line.text(name)));
    frames_.back().cell.calls.push_back(std::move(call));
}

void Elaborator::leave() {
    Frame& frame = frames_.back();
    Cell& cell = frame.cell;
    bind_sources(cell);
    bind_inductors(frame);
    start_voltages();
    if (new_cell(contents(cell, frame.problems))) {
        check_lines(cell);
        place_nodes(frame);
        for (ElabProblem& problem : frame.problems) {
            (problem.is_error ? cell.errors : cell.warnings) += 1;
            problem.path.insert(0, prefix());
        }
        if (!frame.problems.empty() && kept_problems_ < kMaxProblems) {
            kept_problems_ += frame.problems.size();
            const auto id = static_cast<CellId>(circuit_.cells.size());
            problems_.emplace(frame.number, std::make_pair(id, std::move(frame.problems)));
        }
        circuit_.cells.push_back(std::move(cell));
    }
    frames_.pop_back();
    cards_.pop_back();
}

void Elaborator::finish(const Netlist& netlist, const ElabOptions& options) {
    const std::vector<Count> copies = this->copies({root()});
    for (std::size_t id = 0; id < copies.size(); ++id) {
        Cell& cell = circuit_.cells[id];
        cell.copies = copies[id];
        circuit_.errors =
            add_counts(circuit_.errors, multiply_counts(cell.errors, cell.copies));
        circuit_.warnings =
            add_counts(circuit_.warnings, multiply_counts(cell.warnings, cell.copies));
    }
    unused_named_voltages();
    for (auto& [number, of_cell] : problems_) {
        for (ElabProblem& problem : of_cell.second) {
            if (circuit_.problems.size() >= kMaxProblems) break;
            problem.count = copies[of_cell.first];
            circuit_.problems.push_back(std::move(problem));
        }
    }
    circuit_.far_reads = far_reads();
    for (const UndefinedTopParam& found : undefined_top_params(netlist, top())) {
        circuit_problem(true, "",
                        "the top-level `.param` " + quoted(found.problem.value) + " reads " +
                            quoted(found.problem.name) +
                            ", which no top-level `.param` defines: HSPICE rejects the deck");
    }
    // (after the check above, which reads each top-level parameter)
    for (const StatisticalCall& call : statistical_calls()) {
        circuit_problem(true, "", call.message());
    }
    circuit_.temperatures.push_back(circuit_.temperature);
    if (circuit_.cells.back().def != nullptr) return; // ElabOptions::subckt
    AnalysisPlans planned = analysis_plans(netlist, top());
    // (`temp_with_dc_temp`: a sweep of the temperature hides the `.temp` lines)
    if (!options.point.temperature) circuit_.temperatures = std::move(planned.temperatures);
    circuit_.analyses = std::move(planned.plans);
    for (AnalysisProblem& problem : planned.problems) {
        circuit_problem(problem.kind != AnalysisProblem::Kind::Warning, "",
                        std::move(problem.message));
    }
}

// Counts a line to read. At the limit it stops the walk, with an error.
bool Elaborator::one_more_line(const ElementLine& line) {
    if (lines_ < max_lines_) {
        ++lines_;
        if (line.has_error()) {
            error(line, "the parser found an error in the line: its nodes are read, and a value "
                        "can be missing");
        }
        return true;
    }
    circuit_problem(true, "",
                    "the elaboration stops after " + std::to_string(max_lines_) +
                        " lines read: the circuit is not complete");
    stop();
    return false;
}

// ------------------------------------------------------------------- nodes

void Elaborator::add_shared_nodes() {
    circuit_.shared_nodes.push_back("0");
    globals_ = global_nets(path().front(), selector());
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

// HSPICE has one node for each full name: a line that names `Xb.vreg` is on
// the node `vreg` of the instance `Xb` (golden `node_dotted_collision`), and
// `Xb.p` with a port `p` is the node that the port joins (`port_from_outside`).
// The nodes of the cell that have such a name become its `inner_nodes`, or that
// other node of the cell.
void Elaborator::take_inner_nodes(Frame& frame) {
    Cell& cell = frame.cell;
    const auto has_dot = [](string_view name) { return name.find('.') != string_view::npos; };
    if (cell.calls.empty() || std::none_of(cell.nodes.begin(), cell.nodes.end(), has_dot)) return;
    const CellNames& names = call_names(frame);
    const std::size_t first = circuit_.shared_nodes.size() + cell.ports;
    const auto number_of = [&](std::size_t place) { return static_cast<NodeId>(first + place); };
    // What each own node is: itself, another node of the cell, or one in an instance
    std::vector<PathNode> is(cell.nodes.size());
    bool has_path = false;
    for (std::size_t k = 0; k < is.size(); ++k) {
        is[k].node = number_of(k);
        if (find_inner_node(cell, names, cell.nodes[k], is[k])) has_path = true;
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
    for (std::size_t k = 0; k < is.size(); ++k) {
        if (is[k].node != number_of(k)) continue;
        number[k] = number_of(own.size());
        own.push_back(cell.nodes[k]);
    }
    std::unordered_map<FlatNode, NodeId> inner; // (two names can be one node)
    for (std::size_t k = 0; k < is.size(); ++k) {
        if (is[k].node != kNoId) continue;
        const auto [known, is_new] = inner.try_emplace(
            is[k].place, number_of(own.size() + cell.inner_nodes.size()));
        if (is_new) cell.inner_nodes.push_back(is[k].place);
        number[k] = known->second;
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

const Elaborator::CellNames& Elaborator::call_names(Frame& frame) {
    if (frame.names.calls.empty()) frame.names.calls = places(frame.cell.calls);
    return frame.names;
}

const Elaborator::CellNames& Elaborator::names_in(CellId id) {
    const auto [known, is_new] = names_in_.try_emplace(id);
    CellNames& names = known->second;
    if (is_new) {
        const Cell& cell = circuit_.cells[id];
        NodeId number = static_cast<NodeId>(circuit_.shared_nodes.size());
        for (Span port : cell.def->def->ports) {
            names.nodes.emplace(node_key(text_of(cell.def->file->text, port)), number++);
        }
        for (string_view node : cell.nodes) names.nodes.emplace(node_key(node), number++);
        names.calls = places(cell.calls);
        names.inductors = places(cell.inductors);
    }
    return names;
}

// The node with the full name `name` in an instance of the cell `id`; false
// without one. (A `.global` name written so is none: `global_from_outside`.)
bool Elaborator::find_node(CellId id, string_view name, PathNode& found) {
    const CellNames& names = names_in(id);
    // From outside, a port `gnd` has the name `0` only (deck `port_gnd_from_outside`)
    const std::string key = node_key(name);
    const auto own = key == "0" && name != "0" ? names.nodes.end() : names.nodes.find(key);
    if (own == names.nodes.end()) {
        return find_inner_node(circuit_.cells[id], names, name, found);
    }
    found.node = own->second;
    return true;
}

// The same for a node of an instance in `cell`
bool Elaborator::find_inner_node(const Cell& cell, const CellNames& names, string_view path,
                                 PathNode& found) {
    return in_an_instance(cell, names.calls, path, [&](const Call& call, string_view name) {
        PathNode in_call;
        if (!find_node(call.cell, name, in_call)) return false;
        found = seen_from_above(call, in_call);
        return true;
    });
}

// The inductor `name` of `cell`, or of an instance in it (`x1.l1`)
bool Elaborator::find_inductor(const Cell& cell, const CellNames& names, string_view name,
                               FlatInductor& found) {
    const auto own = names.inductors.find(name_key(name));
    if (own != names.inductors.end()) {
        found = own->second;
        return true;
    }
    return in_an_instance(cell, names.calls, name, [&](const Call& call, string_view in_call) {
        FlatInductor place = 0;
        if (!find_inductor(circuit_.cells[call.cell], names_in(call.cell), in_call, place)) {
            return false;
        }
        found = add_counts(call.first_inductor, place);
        return true;
    });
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
    std::string text = "`.connect " + std::string(statement.text(statement->node1)) + " " +
                       std::string(statement.text(statement->node2)) + "`";
    switch (problem.kind) {
    case ConnectProblem::Kind::SameNode:
        add_problem(false, "connect", text + " names one node twice: it joins nothing");
        break;
    case ConnectProblem::Kind::TwoPorts:
        add_problem(true, "connect",
                    text + " joins two ports of subckt " + quoted(path().back().def->name()) +
                        ": HSPICE rejects the definition");
        break;
    case ConnectProblem::Kind::Hierarchical:
        add_problem(false, "connect",
                    text + ": " + quoted(problem.node) +
                        " names a node of another level, which HSPICE does not allow; it is "
                        "read as a node of this level");
        break;
    case ConnectProblem::Kind::Unused:
        add_problem(false, "connect",
                    text + ": no line of this level uses the node " + quoted(problem.node) +
                        ", so HSPICE ignores the statement");
        break;
    case ConnectProblem::Kind::GroundReplaced:
        add_problem(true, "connect",
                    text + " joins the ground to the net " + quoted(problem.node) +
                        ", which keeps that name: HSPICE rejects the deck; the net is read as "
                        "the ground");
        break;
    }
}

// The V sources that the F and H lines name: of the level, also one that comes later
void Elaborator::bind_sources(Cell& cell) {
    if (cell.controlled_sources.empty()) return;
    const auto sources = places(cell.voltage_sources);
    for (ControlledSourceDevice& device : cell.controlled_sources) {
        for (Span written : device.line->controlled_source().ctrl_sources) {
            const string_view name = device.line->text(written);
            const auto found = sources.find(name_key(name));
            device.sources.push_back(found != sources.end() ? found->second : kNoId);
            if (found == sources.end()) {
                error(*device.line, "no voltage source " + quoted(name) + " at its level");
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
    frame.names.inductors = places(cell.inductors);
    for (MutualInductorDevice& device : cell.mutual_inductors) {
        const MutualInductor& written = device.line->mutual_inductor();
        for (auto [name, inductor] : {std::pair(written.l1, &device.l1),
                                      std::pair(written.l2, &device.l2)}) {
            const string_view text = device.line->text(name);
            if (!find_inductor(cell, call_names(frame), text, *inductor)) {
                error(*device.line, "no inductor " + quoted(text) + " at its level");
            }
        }
    }
}

// HSPICE rejects a multiplier of zero or less (golden `elem_m_zero`,
// `m_expr_zero`) and a name that an earlier line of the level has
// (`elem_dup_name`, `hier_dup_instance`), where an instance reads them.
void Elaborator::check_lines(const Cell& cell) {
    NameSet names;
    std::string name;
    auto check = [&](const ElementLine& line, double m) {
        if (!(m > 0)) {
            error(line, "m=" + short_number(m) +
                            " is a multiplier of zero or less, which HSPICE rejects");
        }
        const std::size_t known = names.size();
        name_key(line.name(), name);
        names.add(name);
        if (names.size() == known) {
            error(line, "it has the name of an earlier line of its level: HSPICE rejects the deck");
        }
    };
    for_each_list(cell, [&](const auto& list) {
        for (const auto& device : list) check(*device.line, device.m);
    });
    for (const Call& call : cell.calls) check(*call.line, call.m);
}

// ---------------------------------------------------------------- problems

// Of the line `name` of the level being read; `leave` adds the path.
void Elaborator::add_problem(bool is_error, string_view name, std::string message) {
    std::vector<ElabProblem>& problems = frames_.back().problems;
    // (two values of a line can fail with the same words)
    if (!problems.empty() && problems.back().path == name && problems.back().message == message) {
        return;
    }
    problems.push_back(ElabProblem{is_error, std::string(name), std::move(message), 1});
}

void Elaborator::error(const ElementLine& line, std::string message) {
    add_problem(true, line.name(), std::move(message));
}

void Elaborator::warning(const ElementLine& line, std::string message) {
    add_problem(false, line.name(), std::move(message));
}

// Not of a line of a cell: it counts once.
void Elaborator::circuit_problem(bool is_error, std::string path, std::string message) {
    Count& count = is_error ? circuit_.errors : circuit_.warnings;
    count = add_counts(count, 1);
    if (circuit_.problems.size() >= kMaxProblems) return;
    circuit_.problems.push_back(ElabProblem{is_error, std::move(path), std::move(message), 1});
}

// Of what many lines name, a missing model or subckt: it counts once, with the
// first of the lines.
void Elaborator::shared_problem(bool is_error, const ElementLine& line, std::string message) {
    if (!shared_problems_.insert(ascii_lower(message)).second) return;
    circuit_problem(is_error, prefix() + std::string(line.name()), std::move(message));
}

// HSPICE rejects the deck, unless a region that is not parsed has the card.
void Elaborator::missing_card(const ElementLine& line, std::string message) {
    const bool can_be_there = netlist_.has_protected;
    if (can_be_there) message += "; a `.prot` region, which is not parsed, can have it";
    shared_problem(!can_be_there, line, std::move(message));
}

void Elaborator::problem(const ElementLine* line, SelectError error) {
    if (line != nullptr) {
        black_box(*line, error);
    } else {
        add_problem(true, "if",
                    "the `.if` condition " + quoted(error.name) + " cannot be computed (" +
                        error.error.message() + "): the lines of its block are left out");
    }
}

// ------------------------------------------------- values and parameters

// False when the value is no number: it is then one of the expressions of
// `device`, or an error that names `what`.
bool Elaborator::compute(Device& device, const ElementValue& value, string_view what,
                         double& out) {
    std::string expression;
    const EvalResult result = takes_expression(device.line->kind(), value)
                                  ? scope().eval_for_simulator(value.value, expression)
                                  : scope().eval(value.value, Origin::Kind::Element);
    if (!result.ok) {
        error(*device.line, std::string(what) + ": " + result.error.message());
        return false;
    }
    if (!expression.empty()) {
        device.expressions.push_back(Expression{value.name, std::move(expression)});
        return false;
    }
    out = result.value;
    return true;
}

// A parameter of `device`, unless it cannot be computed. The last `m` counts.
void Elaborator::add_param(Device& device, const ElementValue& value) {
    double number = 0;
    if (!compute(device, value, value.name, number)) return;
    device.params.push_back(Param{value.name, number});
    if (is_multiplier(value.name)) device.m = number;
}

// The same of a line whose keys are not known here. A value with no number is
// no error: it can be a word (`rlgcmodel=w1`).
void Elaborator::add_param_or_word(Device& device, const ElementValue& value) {
    std::string expression;
    if (scope().eval_for_simulator(value.value, expression).ok) {
        add_param(device, value);
    } else {
        device.expressions.push_back(Expression{value.name, std::string(value.value.expr)});
    }
}

// The last `m` of an X line; 1 without one.
double Elaborator::multiplier(const ElementLine& line) {
    double m = 1;
    for (const KeyValue& kv : line.subckt_call().params) {
        if (!is_multiplier(line.text(kv.key))) continue;
        EvalResult result = scope().eval(value_ref(*line.file, kv.value));
        if (result.ok) {
            m = result.value;
        } else {
            error(line, "M: " + result.error.message());
        }
    }
    return m;
}

// ------------------------------------------------------------- model cards

// The model `name` of an R, C, L, D or Q line
ModelId Elaborator::model(const ElementLine& line, string_view name) {
    const LineCard found = finder_.line_card(path(), line.kind(), name);
    if (found.status == LineCard::Status::Found) {
        if (line.kind() == RecordKind::Inductor && inductor_level_wrong(*found.card)) {
            error(line, "the `level` of the model " + quoted(name) +
                            " is not 3, which HSPICE needs for an inductor");
        }
        return card_id(line, *found.card, found.level);
    }
    const MissingCard missing{name, found.card};
    if (found.card == nullptr) {
        missing_card(line, missing_card_message(line.kind(), missing));
    } else {
        shared_problem(true, line, missing_card_message(line.kind(), missing));
    }
    return no_card(line, name);
}

// The ModelCard of `card`, a card of the level `level` of `path()`, that `line`
// uses: computed once for each instance of that level.
ModelId Elaborator::card_id(const ElementLine& line, const Item<Model>& card, std::size_t level) {
    const auto known = cards_[level].find(&card);
    if (known != cards_[level].end()) return known->second;

    ModelCard made;
    made.card = &card;
    made.name = card.text(card->name);
    std::vector<std::string> problems;
    Digest contents;
    contents.add_pointer(&card);
    for (const KeyValue& kv : card->params) {
        const string_view key = card.text(kv.key);
        const EvalResult result =
            path()[level].scope->eval(value_ref(*card.file, kv.value), Origin::Kind::Card);
        contents.add_pointer(key.data());
        if (result.ok) {
            made.params.push_back(Param{key, result.value});
            contents.add(bits_of(result.value));
        } else {
            problems.push_back("the parameter " + quoted(key) + " of model " +
                               quoted(made.name) + ": " + result.error.message());
            contents.add(problems.back());
        }
    }
    const auto next = static_cast<ModelId>(circuit_.models.size());
    const ModelId id = shared_cards_.emplace(contents.value(), next).first->second;
    if (id == next) {
        circuit_.models.push_back(std::move(made));
        for (std::string& message : problems) {
            circuit_problem(true, prefix() + std::string(line.name()), std::move(message));
        }
    }
    cards_[level].emplace(&card, id);
    return id;
}

// The ModelCard, without a card, of the model `name` that `line` cannot use
ModelId Elaborator::no_card(const ElementLine& line, string_view name) {
    const auto next = static_cast<ModelId>(circuit_.models.size());
    const auto [known, is_new] =
        no_cards_.emplace(std::make_pair(line.kind(), ascii_lower(name)), next);
    if (is_new) circuit_.models.push_back(ModelCard{nullptr, name, {}});
    return known->second;
}

// ------------------------------------------------------------------- entry

bool elaborate(const Netlist& netlist, const ElabOptions& options, Circuit& circuit) {
    Elaborator elaborator(netlist, options, circuit);
    if (!elaborator.run(options.subckt)) return false;
    elaborator.finish(netlist, options);
    return true;
}

} // namespace spice
