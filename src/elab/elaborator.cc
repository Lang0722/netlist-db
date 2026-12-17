#include "elab/elaborator.h"

#include <initializer_list>

#include "text/chars.h"
#include "text/number_text.h"

namespace spice {

namespace {

using std::string_view;

// `name` in lower case.
bool is_ground(const std::string& name) {
    return name == "0" || name == "gnd" || name == "gnd!" || name == "ground";
}

void lower_into(std::string& out, string_view name) {
    out.assign(name);
    for (char& c : out) c = ascii_lower(c);
}

// `m`, in any letter case.
bool is_multiplier(string_view name) { return name.size() == 1 && ascii_lower(name[0]) == 'm'; }

std::string quoted(string_view text) {
    std::string out = "`";
    out.append(text).push_back('`');
    return out;
}

} // namespace

Elaborator::Elaborator(const Netlist& netlist, const ElabOptions& options, Circuit& circuit)
    : HierarchyWalk(netlist), options_(options), circuit_(circuit) {
    circuit_ = Circuit();
    circuit_.nodes.push_back(Node{kTopInstance, "0"});
    EvalResult temper = top().scope.get("temper");
    if (temper.ok) circuit_.temperature = temper.value;
}

// ------------------------------------------------------------------ levels

void Elaborator::enter(const ElementLine* line, const SubcktDef* def) {
    Instance instance;
    instance.def = def;
    Frame frame;
    frame.instance = static_cast<InstanceId>(circuit_.instances.size());
    if (line == nullptr) {
        // Where the walk starts: the ports of a subckt there are plain nodes.
        circuit_.instances.push_back(instance);
        frames_.push_back(std::move(frame));
        add_global_nodes();
        connect(frames_.back(), def);
        if (def != nullptr) {
            for (Span port : def->def->ports) (void)node(text_of(def->file->text, port));
        }
    } else {
        const SubcktCall& x = line->subckt_call();
        const ParamScope& scope_of_line = *path()[path().size() - 2].scope;
        InstanceId parent = frames_.back().instance;
        instance.parent = parent;
        instance.name = line->text(x.name);
        instance.m = circuit_.instances[parent].m * multiplier(*line, scope_of_line);
        circuit_.instances.push_back(instance);
        for (std::size_t k = 0; k < x.nodes.size(); ++k) {
            NodeId outer = node(line->text(x.nodes[k]));
            join_port(frame, *def, text_of(def->file->text, def->def->ports[k]), outer,
                      instance.name);
        }
        frames_.push_back(std::move(frame));
        connect(frames_.back(), def);
    }
    cards_.resize(path().size());
}

void Elaborator::leave(const ElementLine*) {
    const Frame& frame = frames_.back();
    for (std::uint32_t at : frame.by_current) bind_sources(frame, circuit_.controlled_sources[at]);
    for (std::uint32_t at : frame.mutual) bind_inductors(frame, circuit_.mutual_inductors[at]);
    frames_.pop_back();
    cards_.pop_back();
}

// ------------------------------------------------------------------- nodes

// From the `.global` lines of the top level.
void Elaborator::add_global_nodes() {
    auto add = [&](const Level& level) {
        for (const Item<Span>& name : level.globals) {
            lower_into(key_, name.text(*name));
            if (is_ground(key_) || globals_.count(key_) != 0) continue;
            globals_.emplace(key_, static_cast<NodeId>(circuit_.nodes.size()));
            circuit_.nodes.push_back(Node{kTopInstance, name.text(*name)});
        }
    };
    add(*path().front().level);
    for (const Level* branch : top().active.branches) add(*branch);
}

NodeId Elaborator::node(string_view name) { return node_of(frames_.back(), name); }

// The ground, a port or known node of the level, a global node, or else a
// new node inside; for a node that `.connect` joins, those of the name that
// its net keeps.
NodeId Elaborator::node_of(Frame& frame, string_view name) {
    lower_into(key_, name);
    if (is_ground(key_)) return kGround;
    if (!frame.joins.joined.empty()) {
        auto joined = frame.joins.joined.find(key_);
        if (joined != frame.joins.joined.end()) {
            name = joined->second;
            lower_into(key_, name);
            if (is_ground(key_)) return kGround;
        }
    }
    auto [own, is_new] = frame.nodes.try_emplace(key_, kGround);
    if (!is_new) return own->second;
    // A name new at this level: the global node, or a new node.
    auto global = globals_.find(key_);
    if (global != globals_.end()) {
        own->second = global->second;
    } else {
        own->second = static_cast<NodeId>(circuit_.nodes.size());
        circuit_.nodes.push_back(Node{frame.instance, name});
    }
    return own->second;
}

// Joins the port `port` of the new instance (level `frame`) to `outer`.
void Elaborator::join_port(Frame& frame, const SubcktDef& def, string_view port, NodeId outer,
                           string_view line_name) {
    lower_into(key_, port);
    if (!is_ground(key_)) {
        frame.nodes[key_] = outer;
    } else if (outer != kGround) {
        // Inside the subckt the name is the ground, whatever the line gives.
        add_problem(false, line_name,
                    "the port " + quoted(port) + " of subckt " + quoted(def.name()) +
                        " is the ground: the node " + quoted(circuit_.node_name(outer)) +
                        " of the line is not joined to it");
    }
}

// The joins of the `.connect` statements of the level just entered (`def`
// null: the top level), with their problems.
void Elaborator::connect(Frame& frame, const SubcktDef* def) {
    const PathLevel& level = path().back();
    if (level.level->connects.empty() && level.branches->empty()) return;
    std::vector<const Item<Connect>*> statements =
        in_order(*level.level, *level.branches, &Level::connects, &BlockPlace::connects);
    if (statements.empty()) return;

    std::vector<string_view> ports;
    if (def != nullptr) {
        for (Span port : def->def->ports) ports.push_back(text_of(def->file->text, port));
    }
    std::vector<string_view> used;
    for (const ElementLine* line :
         in_order(*level.level, *level.branches, &Level::elements, &BlockPlace::elements)) {
        used_nodes(*line, used);
    }
    frame.joins = join_nodes(statements, ports, used);

    // A net that holds a port is the node of the port (deck
    // `connect_port_internal`).
    for (string_view port : ports) {
        lower_into(key_, port);
        auto outer = frame.nodes.find(key_);
        auto joined = frame.joins.joined.find(key_);
        if (outer == frame.nodes.end() || joined == frame.joins.joined.end()) continue;
        lower_into(key_, joined->second);
        if (!is_ground(key_)) frame.nodes.emplace(key_, outer->second);
    }
    // At the top level, a net that holds a `.global` name is that node, also
    // for the lines inside subckts (not probed).
    if (frames_.size() == 1) {
        for (const Item<Connect>* statement : statements) {
            for (Span name : {(*statement)->node1, (*statement)->node2}) {
                lower_into(key_, statement->text(name));
                auto global = globals_.find(key_);
                auto joined = frame.joins.joined.find(key_);
                if (global == globals_.end() || joined == frame.joins.joined.end()) continue;
                lower_into(key_, joined->second);
                auto own = frame.nodes.find(key_);
                auto kept_global = globals_.find(key_);
                if (is_ground(key_)) {
                    global->second = kGround;
                } else if (own != frame.nodes.end()) {
                    global->second = own->second;
                } else if (kept_global != globals_.end()) {
                    global->second = kept_global->second;
                } else {
                    frame.nodes.emplace(key_, global->second);
                }
            }
        }
    }

    for (const ConnectProblem& problem : frame.joins.problems) {
        connect_problem(problem, *statements[problem.statement], def);
    }
}

void Elaborator::connect_problem(const ConnectProblem& problem, const Item<Connect>& statement,
                                 const SubcktDef* def) {
    std::string text = "`.connect " + std::string(statement.text(statement->node1)) + " " +
                       std::string(statement.text(statement->node2)) + "`";
    switch (problem.kind) {
    case ConnectProblem::Kind::SameNode:
        add_problem(false, "connect", text + " names one node twice: it joins nothing");
        break;
    case ConnectProblem::Kind::TwoPorts:
        add_problem(true, "connect",
                    text + " joins two ports of subckt " + quoted(def->name()) +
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

// Appends the nodes that `line` names to `out`.
void Elaborator::used_nodes(const ElementLine& line, std::vector<string_view>& out) {
    auto add = [&](Span name) {
        if (name.is_set()) out.push_back(line.text(name));
    };
    switch (line.kind()) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor:
        add(line.passive().n1);
        add(line.passive().n2);
        break;
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource:
        add(line.source().n1);
        add(line.source().n2);
        break;
    case RecordKind::Mosfet: {
        MosLine mos = selector().read(line, path());
        for (std::size_t k = 0; k < mos.nodes(); ++k) out.push_back(mos.node(k));
        break;
    }
    case RecordKind::Bjt:
        add(line.bjt().nc);
        add(line.bjt().nb);
        add(line.bjt().ne);
        add(line.bjt().ns);
        break;
    case RecordKind::Diode:
        add(line.diode().nplus);
        add(line.diode().nminus);
        break;
    case RecordKind::SubcktCall:
        for (Span node : line.subckt_call().nodes) add(node);
        break;
    case RecordKind::ControlledSource:
        add(line.controlled_source().n1);
        add(line.controlled_source().n2);
        for (const auto& pair : line.controlled_source().ctrl_nodes) {
            add(pair.first);
            add(pair.second);
        }
        break;
    case RecordKind::OtherElement:
        for (Span node : line.other_element().nodes) add(node);
        break;
    default:
        break;
    }
}

// The voltage sources that control an F or H line.
void Elaborator::bind_sources(const Frame& frame, ControlledSourceDevice& device) {
    const ElementLine& line = *device.line;
    const ControlledSource& written = line.controlled_source();
    for (std::size_t k = 0; k < written.ctrl_sources.size(); ++k) {
        string_view name = line.text(written.ctrl_sources[k]);
        auto found = frame.voltage_sources.find(ascii_lower(name));
        if (found == frame.voltage_sources.end()) {
            error(line, "no voltage source " + quoted(name) + " at its level");
        } else {
            circuit_.control_sources[device.inputs.first + k] = found->second;
        }
    }
}

// The two inductors of a K line.
void Elaborator::bind_inductors(const Frame& frame, MutualInductorDevice& device) {
    const ElementLine& line = *device.line;
    auto find = [&](Span name_span, std::uint32_t& out) {
        string_view name = line.text(name_span);
        auto found = frame.inductors.find(ascii_lower(name));
        if (found == frame.inductors.end()) {
            error(line, "no inductor " + quoted(name) + " at its level");
        } else {
            out = found->second;
        }
    };
    find(line.mutual_inductor().l1, device.l1);
    find(line.mutual_inductor().l2, device.l2);
}

// ---------------------------------------------------------------- problems

// `name` empty: a problem of the whole circuit.
void Elaborator::add_problem(bool is_error, string_view name, std::string message) {
    ElabProblem problem;
    problem.is_error = is_error;
    if (!name.empty()) {
        problem.path = circuit_.instance_path(frames_.back().instance);
        if (!problem.path.empty()) problem.path.push_back('.');
        problem.path.append(name);
    }
    problem.message = std::move(message);
    // A MOSFET computes its size for its model, and again as parameters:
    // a value that fails says so twice (`W: ...`, then `w: ...`).
    if (!circuit_.problems.empty()) {
        const ElabProblem& last = circuit_.problems.back();
        if (last.path == problem.path && equals_ignore_case(last.message, problem.message)) return;
    }
    (is_error ? circuit_.errors : circuit_.warnings) += 1;
    if (circuit_.problems.size() < kMaxProblems) circuit_.problems.push_back(std::move(problem));
}

void Elaborator::error(const ElementLine& line, std::string message) {
    add_problem(true, line.name(), std::move(message));
}

void Elaborator::warning(const ElementLine& line, std::string message) {
    add_problem(false, line.name(), std::move(message));
}

void Elaborator::problem(string_view name, string_view, SelectError error) {
    const char* left_out = ": its instance is left out";
    std::string message;
    switch (error.kind) {
    case SelectError::Kind::NoSubckt:
        message = "no definition of subckt " + quoted(error.name) + left_out;
        break;
    case SelectError::Kind::NodeCount:
        message = std::to_string(error.count) + " node(s), and subckt " + quoted(error.name) +
                  " has " + std::to_string(error.ports) + " port(s)" + left_out;
        break;
    case SelectError::Kind::Recursive:
        message = "inside the definition of subckt " + quoted(error.name) + ", which it calls" +
                  left_out;
        break;
    case SelectError::Kind::TooDeep:
        message = "an instance of subckt " + quoted(error.name) + " below " +
                  std::to_string(kMaxHierarchyDepth) + " levels" + left_out;
        break;
    case SelectError::Kind::Condition:
        message = "the `.if` condition " + quoted(error.name) + " cannot be computed (" +
                  error.error.message() + "): the lines of its block are left out";
        break;
    default:
        message = error.message();
        break;
    }
    add_problem(true, name, std::move(message));
}

// ------------------------------------------------- values and parameters

void Elaborator::read_values(const ElementLine& line) {
    element_values(line, path(), finder_, selector(), values_);
}

// False, with an error of `line` that names `what`, when the value cannot
// be computed.
bool Elaborator::compute(const ElementLine& line, ValueRef value, string_view what, double& out) {
    EvalResult result = scope().eval(value, Origin::Kind::Element);
    if (!result.ok) {
        error(line, std::string(what) + ": " + result.error.message());
        return false;
    }
    out = result.value;
    return true;
}

// A parameter of the device of `line`, unless it cannot be computed.
void Elaborator::add_param(const ElementLine& line, const ElementValue& value) {
    double number = 0;
    if (compute(line, value.value, value.name, number)) {
        circuit_.params.push_back(Param{value.name, number});
    }
}

// The last `m` of an X line; 1 without one.
double Elaborator::multiplier(const ElementLine& line, const ParamScope& scope) {
    read_values(line);
    double m = 1;
    for (const ElementValue& value : values_.values) {
        if (!is_multiplier(value.name)) continue;
        EvalResult result = scope.eval(value.value);
        if (result.ok) {
            m = result.value;
        } else {
            error(line, "M: " + result.error.message());
        }
    }
    return m;
}

// Fills what every device has: its line, instance, multiplier and
// parameters (those added from `first_param` on).
void Elaborator::finish(Device& device, const ElementLine& line, std::uint64_t first_param) {
    device.line = &line;
    device.instance = frames_.back().instance;
    device.params.first = first_param;
    device.params.count = static_cast<std::uint32_t>(circuit_.params.size() - first_param);
    double m = 1;
    for (const Param* p = circuit_.begin(device.params); p != circuit_.end(device.params); ++p) {
        if (is_multiplier(p->name)) m = p->value;
    }
    device.m = circuit_.instances[device.instance].m * m;
}

// ------------------------------------------------------------- model cards

// kNoId, with an error, without a card `name` that `line` can use.
ModelId Elaborator::model(const ElementLine& line, string_view name) {
    LineCard found = finder_.line_card(path(), line.kind(), name);
    switch (found.status) {
    case LineCard::Status::Found:
        return card_id(line, *found.card, found.level);
    case LineCard::Status::NoCard:
        error(line, "no model " + quoted(name));
        break;
    case LineCard::Status::WrongType:
        error(line, "the model " + quoted(name) + " is of the type " +
                        quoted(found.card->text((*found.card)->type_text)) +
                        ", which this line cannot use");
        break;
    }
    return kNoId;
}

ModelId Elaborator::card_id(const ElementLine& line, const Item<Model>& card, std::size_t level) {
    auto known = cards_[level].find(&card);
    if (known != cards_[level].end()) return known->second;

    const ParamScope& scope_of_card = *path()[level].scope;
    Slice params;
    params.first = circuit_.params.size();
    for (const KeyValue& kv : card->params) {
        string_view key = card.text(kv.key);
        EvalResult result = scope_of_card.eval(value_ref(*card.file, kv.value), Origin::Kind::Card);
        if (result.ok) {
            circuit_.params.push_back(Param{key, result.value});
        } else {
            error(line, "the parameter " + quoted(key) + " of model " +
                            quoted(card.text(card->name)) + ": " + result.error.message());
        }
    }
    params.count = static_cast<std::uint32_t>(circuit_.params.size() - params.first);

    ModelId id = kNoId;
    if (level == 0) {
        // A card of the top level has one set of values.
        id = static_cast<ModelId>(circuit_.models.size());
        circuit_.models.push_back(ModelCard{&card, params});
    } else {
        id = shared_card(card, params);
    }
    cards_[level].emplace(&card, id);
    return id;
}

// `params` are the last ones of Circuit::params. A card with the same values
// is reused (and `params` are taken away); else a new one is made.
ModelId Elaborator::shared_card(const Item<Model>& card, Slice params) {
    // FNV-1a of the card and its values, one number at a time.
    std::uint64_t hash = 14695981039346656037ull;
    auto mix = [&](std::uint64_t bits) { hash = (hash ^ bits) * 1099511628211ull; };
    mix(reinterpret_cast<std::uintptr_t>(&card));
    for (const Param* p = circuit_.begin(params); p != circuit_.end(params); ++p) {
        mix(bits_of(p->value));
    }

    auto same_values = [&](const ModelCard& other) {
        if (other.card != &card || other.params.count != params.count) return false;
        const Param* a = circuit_.begin(params);
        const Param* b = circuit_.begin(other.params);
        for (std::uint32_t k = 0; k < params.count; ++k) {
            // The same name: a parameter that failed is in neither list.
            if (a[k].name.data() != b[k].name.data()) return false;
            if (bits_of(a[k].value) != bits_of(b[k].value)) return false;
        }
        return true;
    };
    auto candidates = shared_.equal_range(hash);
    for (auto it = candidates.first; it != candidates.second; ++it) {
        if (same_values(circuit_.models[it->second])) {
            circuit_.params.resize(params.first);
            return it->second;
        }
    }
    ModelId id = static_cast<ModelId>(circuit_.models.size());
    circuit_.models.push_back(ModelCard{&card, params});
    shared_.emplace(hash, id);
    return id;
}

// ------------------------------------------------------------------- entry

bool elaborate(const Netlist& netlist, const ElabOptions& options, Circuit& circuit) {
    Elaborator elaborator(netlist, options, circuit);
    if (!elaborator.run(options.subckt)) return false;
    circuit.far_reads = elaborator.far_reads();
    return true;
}

} // namespace spice
