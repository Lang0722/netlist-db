#include "elab/elaborator.h"

#include <algorithm>
#include <utility>

#include "elab/analysis_plans.h"
#include "elab/output_plans.h"
#include "hier/instance.h"
#include "hier/roots.h"
#include "netlist/level_walk.h"
#include "text/chars.h"
#include "text/digest.h"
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

void add(Digest& digest, const BlackBox& device) {
    add(digest, base(device));
    digest.add_pointer(device.def);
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

Digest contents(const Cell& cell, const ProblemList::OfLevel& problems) {
    Digest digest;
    for (string_view name : cell.port_names) digest.add(name);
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
    for (const auto& [problem, place] : problems) {
        digest.add(problem);
        digest.add(place);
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

ElabProblem::Kind kind_of(const EvalError& error) {
    using Kind = ElabProblem::Kind;
    switch (error.kind) {
    case EvalError::Kind::Undefined: return Kind::UndefinedParam;
    case EvalError::Kind::UnknownFunction: return Kind::UndefinedFunction;
    case EvalError::Kind::Statistical: return Kind::Statistical;
    case EvalError::Kind::OverrideSelf: return Kind::OverrideSelf;
    case EvalError::Kind::Fault: return Kind::ParserError; // (the parser gave it a diagnostic)
    default: return Kind::BadValue;
    }
}

// Of what is written at `at` of `file`
ElabProblem problem_at(ElabProblem::Kind kind, bool is_error, const SourceFile* file, Span at,
                       std::string message) {
    ElabProblem problem;
    problem.kind = kind;
    problem.is_error = is_error;
    problem.message = std::move(message);
    problem.file = file;
    problem.at = at;
    return problem;
}

// Whether HSPICE rejects a parameter that no line reads. It runs `1/0` and `time` (decks
// `pass_div_zero_unread`, `eff_body_time` of scripts/hspice_kit/choices).
bool is_rejected(const EvalResult& value) {
    if (value.ok) return false;
    switch (value.error.kind) {
    case EvalError::Kind::NotFinite:
    case EvalError::Kind::NotStatic:
    case EvalError::Kind::TooManyCalls:
    case EvalError::Kind::TooDeep: return false;
    default: return true;
    }
}

// HSPICE evaluates each parameter that is in effect at a level, read or not: of each name the last
// statement, unless the X line passes a value (decks `eff_*`, `default_*`). The problems of those
// that the statements of `level` define
std::vector<ElabProblem> param_problems(const PathLevel& level) {
    std::vector<ElabProblem> problems;
    EvalResult value;
    Origin in_effect;
    const auto check = [&](const SourceFile* file, const KeyValue& kv) {
        if (kv.value.is_number()) return;
        const string_view key = text_of(file->text, kv.key);
        if (!level.scope->own(key, value, in_effect) || in_effect.file != file ||
            in_effect.key.start != kv.key.start || !is_rejected(value)) {
            return;
        }
        // (HSPICE runs a ring of parameters at the top level: `eff_top_ring`)
        const EvalError& error = value.error;
        if (level.def == nullptr && error.kind == EvalError::Kind::Recursive &&
            error.detail != error.name + " -> " + error.name) {
            return;
        }
        problems.push_back(problem_at(kind_of(error), true, file, kv.key, error.message()));
        problems.back().value = key;
    };
    if (level.def != nullptr) {
        for (const KeyValue& kv : level.def->def->params) check(level.def->file, kv);
    }
    for (const Item<KeyValue>* param :
         in_order(*level.level, *level.branches, &Level::params, &BlockPlace::params)) {
        check(param->file, **param);
    }
    return problems;
}

} // namespace

Elaborator::Elaborator(const Netlist& netlist, const ElabOptions& options, Circuit& circuit)
    : CellWalk(netlist, /*values=*/true, options.share_cells, options.point), netlist_(netlist),
      circuit_(circuit), max_lines_(options.max_lines), problems_(netlist),
      cell_names_(circuit) {
    circuit_ = Circuit();
    for_each_level(netlist.top, [&](const Level& level) { max_lines_ += level.elements.size(); });
    EvalResult temper = top().scope.get("temper");
    if (temper.ok) circuit_.temperature = temper.value;
    circuit_.nominal_temperature = top().tnom;
    // Whatever the root: HSPICE evaluates the parameters of the top level.
    const PathLevel level{&top().scope, &netlist.top, &top().active.branches};
    for (ElabProblem& problem : param_problems(level)) {
        problems_.add_once(std::move(problem), true);
    }
    read_named_voltages();
}

// ------------------------------------------------------------------- cells

void Elaborator::enter() {
    const bool is_root = frames_.empty();
    frames_.emplace_back();
    Frame& frame = frames_.back();
    frame.cell.def = path().back().def;
    cards_.resize(path().size());
    if (circuit_.shared_nodes.empty()) add_shared_nodes();
    if (frame.cell.def != nullptr) {
        for (ElabProblem& problem : param_problems(path().back())) {
            level_problem(std::move(problem));
        }
    }
    connect();
    if (is_root) {
        for (string_view port : port_names(frame.cell.def)) (void)node(port);
        return;
    }
    const std::vector<Span>& ports = frame.cell.def->def->ports;
    frame.cell.ports = static_cast<std::uint32_t>(ports.size());
    frame.nodes.reserve(2 * ports.size());
    for (std::size_t k = 0; k < ports.size(); ++k) {
        const string_view name =
            frame.joins.node_of(text_of(frame.cell.def->file->text, ports[k]));
        if (!frame.joins.joined.empty()) frame.cell.port_names.push_back(name);
        // Of two ports on one net, the first is its node.
        node_key(name, key_);
        frame.nodes.emplace(key_, static_cast<NodeId>(circuit_.shared_nodes.size() + k));
    }
}

void Elaborator::subckt_line(const ElementLine& line, const SubcktDef*) {
    (void)one_more_line(line);
}

// HSPICE evaluates each value that the line passes, read or not (decks `pass_*`).
void Elaborator::passed(const ElementLine& line, const ParamScope& child) {
    EvalResult value;
    Origin origin;
    for (const KeyValue& kv : line.subckt_call().params) {
        const string_view key = line.text(kv.key);
        if (kv.value.is_number() || is_multiplier(key)) continue;
        if (child.own(key, value, origin) && is_rejected(value)) {
            value_error(line, key, value.error);
        }
    }
}

void Elaborator::called(const ElementLine& line, CellId id) {
    Call call;
    call.line = &line;
    call.cell = id;
    const EvalResult m = instance_multiplier(line, scope());
    if (!m.ok) value_error(line, "m", m.error);
    call.m = m.ok ? m.value : 1;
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
        check_multipliers(cell);
        check_names(frame.lines);
        place_nodes(frame);
        problems_.add_cell(static_cast<CellId>(circuit_.cells.size()), cell.def,
                           std::move(frame.problems));
        circuit_.cells.push_back(std::move(cell));
    }
    frames_.pop_back();
    cards_.pop_back();
}

// After the run from `root`
void Elaborator::finish(const SubcktDef* root, const ElabOptions& options) {
    circuit_.root_cell = this->root();
    unused_named_voltages();
    circuit_.far_reads = far_reads();
    for (const StatisticalCall& call : statistical_calls()) {
        circuit_problem(Kind::StatisticalParam, true, call.origin.file, call.origin.key,
                        call.message());
    }
    analyses(options);
    if (options.unreached) read_unreached(root);
    const std::vector<Count> copies = this->copies({circuit_.root_cell});
    for (std::size_t id = 0; id < copies.size(); ++id) circuit_.cells[id].copies = copies[id];
    circuit_.problems = problems_.take(copies);
    for (const ElabProblem& problem : circuit_.problems) {
        if (problem.count > 0) ++(problem.is_error ? circuit_.errors : circuit_.warnings);
    }
}

// The top level and the subckts that the run from `root` did not read, each from where it is
// written. Those that no X line calls come first, so that most of the others are read in one.
void Elaborator::read_unreached(const SubcktDef* root) {
    is_reached_ = false;
    lines_ = 0;
    for (const Cell& cell : circuit_.cells) reached_.insert(cell.def);
    if (root != nullptr) run(nullptr);
    std::unordered_set<std::string> called;
    for_each_level(netlist_.top, [&](const Level& level) {
        for (const ElementLine& line : level.elements) {
            if (line.kind() != RecordKind::SubcktCall) continue;
            called.insert(subckt_key(line.text(line.subckt_call().subckt)));
        }
    });
    std::unordered_set<const SubcktDef*> known;
    std::size_t next = 0;
    const auto is_known = [&](const SubcktDef* def) {
        for (; next < circuit_.cells.size(); ++next) known.insert(circuit_.cells[next].def);
        return known.count(def) != 0;
    };
    const std::vector<const SubcktDef*> all = all_definitions(netlist_);
    for (const bool is_called : {false, true}) {
        for (const SubcktDef* def : all) {
            const bool here = is_called || called.count(subckt_key(def->name())) == 0;
            if (here && !is_known(def)) run(def);
        }
    }
}

void Elaborator::analyses(const ElabOptions& options) {
    circuit_.temperatures.push_back(circuit_.temperature);
    if (circuit_.cells[circuit_.root_cell].def != nullptr) return; // ElabOptions::subckt
    AnalysisPlans planned = analysis_plans(netlist_, top());
    // (`temp_with_dc_temp`: a sweep of the temperature hides the `.temp` lines)
    if (!options.point.temperature) circuit_.temperatures = std::move(planned.temperatures);
    circuit_.analyses = std::move(planned.plans);
    for (AnalysisProblem& problem : planned.problems) {
        circuit_problem(Kind::Analysis, problem.kind != AnalysisProblem::Kind::Warning,
                        problem.line->file, (*problem.line)->name, std::move(problem.message));
    }
    OutputPlans read = output_plans(netlist_, top(), circuit_);
    circuit_.outputs = std::move(read.outputs);
    circuit_.measures = std::move(read.measures);
    for (OutputProblem& problem : read.problems) {
        circuit_problem(Kind::Output, problem.is_error(), problem.line->file, problem.line->name(),
                        std::move(problem.message));
    }
}

// Counts a line to read. At the limit it stops the walk, with an error.
bool Elaborator::one_more_line(const ElementLine& line) {
    if (lines_ == max_lines_) {
        if (is_reached_) {
            add_problem(Kind::TooLarge, true, line, "",
                        "the elaboration stops here, after " + std::to_string(max_lines_) +
                            " lines read: the circuit is not complete");
        }
        stop();
        return false;
    }
    ++lines_;
    frames_.back().lines.push_back(&line);
    if (line.has_error()) {
        add_problem(Kind::ParserError, true, line, "",
                    "the parser found an error in the line: its nodes are read, and a value can "
                    "be missing");
    }
    return true;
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
    const auto add = [&](bool is_error, std::string message) {
        statement_problem(Kind::Connect, is_error, statement.file, statement->node1,
                          text + message);
    };
    switch (problem.kind) {
    case ConnectProblem::Kind::SameNode:
        add(false, " names one node twice: it joins nothing");
        break;
    case ConnectProblem::Kind::TwoPorts:
        add(true, " joins two ports of subckt " + quoted(path().back().def->name()) +
                      ": HSPICE rejects the definition");
        break;
    case ConnectProblem::Kind::Hierarchical:
        add(false, ": " + quoted(problem.node) +
                       " names a node of another level, which HSPICE does not allow; it is read "
                       "as a node of this level");
        break;
    case ConnectProblem::Kind::Unused:
        add(false, ": no line of this level uses the node " + quoted(problem.node) +
                       ", so HSPICE ignores the statement");
        break;
    case ConnectProblem::Kind::GroundReplaced:
        add(true, " joins the ground to the net " + quoted(problem.node) +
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
        for (Span written : device.line->controlled_source().ctrl_sources) {
            const string_view name = device.line->text(written);
            const std::uint32_t place = sources.find(name, names);
            device.sources.push_back(place != NameTable::kNone ? place : kNoId);
            if (place == NameTable::kNone) {
                error(Kind::MissingDevice, *device.line,
                      "no voltage source " + quoted(name) + " at its level");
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
        for (auto [name, inductor] : {std::pair(written.l1, &device.l1),
                                      std::pair(written.l2, &device.l2)}) {
            const string_view text = device.line->text(name);
            const std::uint32_t place = inductors.find(text, names);
            if (place != NameTable::kNone) {
                *inductor = place;
            } else if (!find_inner_inductor(frame, text, *inductor)) {
                error(Kind::MissingDevice, *device.line,
                      "no inductor " + quoted(text) + " at its level");
            }
        }
    }
}

// HSPICE rejects a multiplier of zero or less, where an instance reads it (golden `elem_m_zero`,
// `m_expr_zero`, `elem_m_zero_unused`).
void Elaborator::check_multipliers(const Cell& cell) {
    const auto check = [&](const auto& list) {
        for (const auto& one : list) {
            if (one.m > 0) continue;
            error(Kind::Multiplier, *one.line,
                  "`m=" + short_number(one.m) +
                      "` is a multiplier of zero or less, which HSPICE rejects");
        }
    };
    for_each_list(cell, check);
    check(cell.calls);
}

void Elaborator::check_names(const std::vector<const ElementLine*>& lines) {
    for (const SameName& same : same_names(lines)) {
        const ElementLine& line = *same.line;
        const ElementLine& first = *same.first;
        const Span at = first.name_span();
        if (first.file == line.file && at.start == line.name_span().start) {
            error(Kind::FileTwice, line,
                  "the file " + quoted(line.file->path) +
                      " is included twice in this level, so each of its lines is there twice, "
                      "which HSPICE rejects");
            continue;
        }
        std::string which = "line " + std::to_string(at.line);
        if (first.file != line.file) which += " of " + quoted(first.file->path);
        error(Kind::DuplicateName, line, which + " has this name already, which HSPICE rejects");
    }
}

// ---------------------------------------------------------------- problems

void Elaborator::add_problem(Kind kind, bool is_error, const ElementLine& line,
                             string_view value, std::string message) {
    ElabProblem problem =
        problem_at(kind, is_error, line.file, line.name_span(), std::move(message));
    problem.value = value;
    problem.line = &line;
    problem.def = path().back().def;
    problem.path = prefix() + std::string(line.name());
    add_to_level(std::move(problem));
}

// A line that the parser found an error in has no other problem: they can follow from it.
void Elaborator::error(Kind kind, const ElementLine& line, std::string message) {
    if (!line.has_error()) add_problem(kind, true, line, "", std::move(message));
}

void Elaborator::warning(Kind kind, const ElementLine& line, std::string message) {
    if (!line.has_error()) add_problem(kind, false, line, "", std::move(message));
}

void Elaborator::value_error(const ElementLine& line, string_view value, const EvalError& error) {
    if (!line.has_error()) add_problem(kind_of(error), true, line, value, error.message());
}

void Elaborator::statement_problem(Kind kind, bool is_error, const SourceFile* file, Span at,
                                   std::string message) {
    level_problem(problem_at(kind, is_error, file, at, std::move(message)));
}

// Of a statement of the level being read: `problem` gets its level and its path.
void Elaborator::level_problem(ElabProblem problem) {
    problem.def = path().back().def;
    problem.path = prefix();
    if (!problem.path.empty()) problem.path.pop_back(); // the `.` at its end
    add_to_level(std::move(problem));
}

// The lines of a subckt that the root reaches are checked in the instances from the root: the deck
// has no instance of it in a subckt that the root does not reach.
void Elaborator::add_to_level(ElabProblem problem) {
    if (reached_.count(problem.def) != 0) return;
    problems_.add(std::move(problem), frames_.back().problems);
}

void Elaborator::circuit_problem(Kind kind, bool is_error, const SourceFile* file, Span at,
                                 std::string message) {
    problems_.add_once(problem_at(kind, is_error, file, at, std::move(message)), is_reached_);
}

void Elaborator::problem(const ElementLine* line, SelectError error) {
    if (line != nullptr) {
        black_box(*line, error);
    } else {
        const Pos at = error.block->pos;
        statement_problem(Kind::Condition, true, error.block->file,
                          Span(at.start, at.start, at.line),
                          "the `.if` condition " + quoted(error.name) + " cannot be computed (" +
                              error.error.message() + "): the lines of its block are left out");
    }
}

// ------------------------------------------------- values and parameters

// False when the value is no number: it is then one of the expressions of
// `device`, or an error.
bool Elaborator::compute(Device& device, const ElementValue& value, double& out) {
    std::string expression;
    const EvalResult result = takes_expression(device.line->kind(), value)
                                  ? scope().eval_for_simulator(value.value, expression)
                                  : scope().eval(value.value, Origin::Kind::Element);
    if (!result.ok) {
        value_error(*device.line, value.name, result.error);
        return false;
    }
    if (!expression.empty()) {
        device.expressions.push_back(Expression{value.name, std::move(expression)});
        return false;
    }
    out = result.value;
    return true;
}

// A parameter of `device`, whose model is known, unless it cannot be computed. The last `m`
// counts.
void Elaborator::add_param(Device& device, const ElementValue& value) {
    double number = 0;
    if (!compute(device, value, number)) return;
    const Item<Model>* card = device.model == kNoId ? nullptr : circuit_.models[device.model].card;
    number *= scale_factor(selector().options().scale, device.line->kind(), card, value.name);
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

// ------------------------------------------------------------- model cards

// The model `name` of an R, C, L, D or Q line
ModelId Elaborator::model(const ElementLine& line, string_view name) {
    const LineCard found = finder_.line_card(path(), line.kind(), name);
    if (found.status == LineCard::Status::Found) {
        if (line.kind() == RecordKind::Inductor && inductor_level_wrong(*found.card)) {
            error(Kind::InductorLevel, line,
                  "the `level` of the model " + quoted(name) +
                      " is not 3, which HSPICE needs for an inductor");
        }
        return card_id(line, *found.card, found.level);
    }
    error(found.card == nullptr ? Kind::MissingModel : Kind::WrongModel, line,
          missing_card_message(line.kind(), name, found));
    return no_card(line, name);
}

// `1`, or `(1)`: the only forms of the `level` of a card (decks `mdl_level_*` of
// scripts/hspice_kit/choices)
static bool is_plain_number(const Item<Model>& card, const Value& value) {
    return value.is_number() || (!value.quoted() && starts_with(card.text(value.text()), '('));
}

// The ModelCard of `card`, a card of the level `level` of `path()`, that `line`
// uses: computed once for each instance of that level.
ModelId Elaborator::card_id(const ElementLine& line, const Item<Model>& card, std::size_t level) {
    const auto known = cards_[level].find(&card);
    if (known != cards_[level].end()) return known->second;

    ModelCard made;
    made.card = &card;
    made.name = card.text(card->name);
    std::vector<ElabProblem> problems;
    const auto problem = [&](const KeyValue& kv, Kind kind, std::string message) {
        problems.push_back(problem_at(kind, true, card.file, kv.key, std::move(message)));
        problems.back().value = card.text(kv.key);
    };
    Digest contents;
    contents.add_pointer(&card);
    for (const KeyValue& kv : card->params) {
        const string_view key = card.text(kv.key);
        if (equals_ignore_case(key, "level") && !is_plain_number(card, kv.value)) {
            problem(kv, Kind::BadValue,
                    "HSPICE takes a plain number only, and rejects a name or an expression");
            continue;
        }
        const EvalResult result =
            path()[level].scope->eval(value_ref(*card.file, kv.value), Origin::Kind::Card);
        contents.add_pointer(key.data());
        if (result.ok) {
            made.params.push_back(Param{key, result.value});
            contents.add(bits_of(result.value));
        } else {
            problem(kv, kind_of(result.error), result.error.message());
            contents.add(problems.back().message);
        }
    }
    const auto next = static_cast<ModelId>(circuit_.models.size());
    const ModelId id = shared_cards_.emplace(contents.value(), next).first->second;
    if (id == next) {
        circuit_.models.push_back(std::move(made));
        for (ElabProblem& found : problems) {
            found.def = path()[level].def;
            found.path = prefix() + std::string(line.name());
            problems_.add_once(std::move(found), is_reached_);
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

void elaborate_from(const Netlist& netlist, const SubcktDef* root, const ElabOptions& options,
                    Circuit& circuit) {
    Elaborator elaborator(netlist, options, circuit);
    elaborator.run(root);
    elaborator.finish(root, options);
}

bool elaborate(const Netlist& netlist, const ElabOptions& options, Circuit& circuit) {
    Elaborator elaborator(netlist, options, circuit);
    const SubcktDef* root = options.subckt.empty() ? nullptr
                                                   : elaborator.top_subckt(options.subckt);
    if (root == nullptr && !options.subckt.empty()) return false;
    elaborator.run(root);
    elaborator.finish(root, options);
    return true;
}

} // namespace spice
