#include "elab/elaborator.h"

#include "hier/instance.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice {

namespace {

using std::string_view;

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

void Elaborator::subckt_line(const ElementLine& line, const SubcktDef*) { subckt_line_ = &line; }

void Elaborator::enter() {
    const ElementLine* line = frames_.empty() ? nullptr : subckt_line_;
    const SubcktDef* def = path().back().def;
    Instance instance;
    instance.def = def;
    Frame frame;
    frame.instance = static_cast<InstanceId>(circuit_.instances.size());
    if (line == nullptr) {
        // Where the walk starts: the ports of a subckt there are plain nodes.
        circuit_.instances.push_back(instance);
        frames_.push_back(std::move(frame));
        add_global_nodes();
        connect(def);
        for (string_view port : port_names(def)) (void)node(port);
    } else {
        const SubcktCall& x = line->subckt_call();
        const ParamScope& scope_of_line = *path()[path().size() - 2].scope;
        InstanceId parent = frames_.back().instance;
        instance.parent = parent;
        instance.name = line->text(x.name);
        instance.m = circuit_.instances[parent].m * multiplier(*line, scope_of_line);
        circuit_.instances.push_back(instance);
        outer_.clear();
        for (Span name : x.nodes) outer_.push_back(node(line->text(name)));
        frames_.push_back(std::move(frame));
        connect(def);
        Frame& inside = frames_.back();
        for (std::size_t k = 0; k < outer_.size(); ++k) {
            node_key(inside.joins.node_of(text_of(def->file->text, def->def->ports[k])), key_);
            inside.nodes.emplace(key_, outer_[k]);
            if (key_ == "0") inside.has_ground_port = true;
        }
    }
    cards_.resize(path().size());
}

void Elaborator::leave() {
    const Frame& frame = frames_.back();
    for (std::uint32_t at : frame.by_current) bind_sources(frame, circuit_.controlled_sources[at]);
    for (std::uint32_t at : frame.mutual) bind_inductors(frame, circuit_.mutual_inductors[at]);
    frames_.pop_back();
    cards_.pop_back();
}

// ------------------------------------------------------------------- nodes

void Elaborator::add_global_nodes() {
    globals_ = global_nets(path().front(), selector());
    for (string_view name : globals_.names) {
        global_nodes_.emplace(node_key(name), static_cast<NodeId>(circuit_.nodes.size()));
        circuit_.nodes.push_back(Node{kTopInstance, name});
    }
    // The names that the top level joins to another one of them
    for (const auto& [key, net] : globals_.net_of) {
        if (net != "0") global_nodes_.emplace(key, global_nodes_.at(net));
    }
}

// By the rule of netlist/level_nets.h: the names of the level read before,
// with the ports, are in `Frame::nodes`.
NodeId Elaborator::node(string_view name) {
    Frame& frame = frames_.back();
    name = frame.joins.node_of(name);
    node_key(name, key_);
    if (key_ == "0" && !frame.has_ground_port) return kGround;
    auto [own, is_new] = frame.nodes.try_emplace(key_, kGround);
    if (!is_new) return own->second;
    switch (net_kind(key_, false, globals_)) {
    case NetKind::Port:
    case NetKind::Ground: break;
    case NetKind::Global: own->second = global_nodes_.at(key_); break;
    case NetKind::Local:
        own->second = static_cast<NodeId>(circuit_.nodes.size());
        circuit_.nodes.push_back(Node{frame.instance, name});
        break;
    }
    return own->second;
}

// The joins of the `.connect` statements of the level just entered (`def`
// null: the top level), with their problems.
void Elaborator::connect(const SubcktDef* def) {
    const std::vector<const Item<Connect>*> statements = connects_of(path().back());
    if (statements.empty()) return;
    Frame& frame = frames_.back();
    frame.joins = instance_joins(statements, path(), selector());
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

void Elaborator::problem(const ElementLine* line, SelectError error) {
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
    add_problem(true, line != nullptr ? line->name() : "if", std::move(message));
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
