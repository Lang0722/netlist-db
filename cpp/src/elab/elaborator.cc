#include "elab/elaborator.h"

#include <cstring>

#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// `name`, in lower case, is a name of the ground
bool is_ground(const std::string& name) {
    return name == "0" || name == "gnd" || name == "gnd!" || name == "ground";
}

void lower_into(std::string& out, string_view name) {
    out.assign(name);
    for (char& c : out) c = ascii_lower(c);
}

// The bits of `x`: two values are the same when their bits are
std::uint64_t bits_of(double x) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &x, sizeof bits);
    return bits;
}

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
        // The level where the walk starts. The ports of a subckt there
        // are nodes like the others.
        circuit_.instances.push_back(instance);
        frames_.push_back(std::move(frame));
        add_global_nodes();
        if (def != nullptr) {
            for (Span port : def->def->ports) (void)node(text_of(def->file->text, port));
        }
    } else {
        const SubcktCall& x = line->subckt_call();
        const ParamScope& scope_of_line = *path()[path().size() - 2].scope;
        InstanceId parent = frames_.back().instance;
        instance.parent = parent;
        instance.name = line->text(x.name);
        instance.m = circuit_.instances[parent].m * multiplier(*line, x.params, scope_of_line);
        circuit_.instances.push_back(instance);
        for (std::size_t k = 0; k < x.nodes.size(); ++k) {
            NodeId outer = node(line->text(x.nodes[k]));
            join_port(frame, *def, text_of(def->file->text, def->def->ports[k]), outer,
                      instance.name);
        }
        frames_.push_back(std::move(frame));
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

// The nodes of the `.global` lines of the top level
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

// The node that the level being read calls `name`
NodeId Elaborator::node(string_view name) { return node_of(frames_.back(), name); }

// The node that the level of `frame` calls `name`: the ground, a port or
// a node that it has already, a global node, or else a new node inside
NodeId Elaborator::node_of(Frame& frame, string_view name) {
    lower_into(key_, name);
    if (is_ground(key_)) return kGround;
    auto own = frame.nodes.find(key_);
    if (own != frame.nodes.end()) return own->second;
    auto global = globals_.find(key_);
    if (global != globals_.end()) return global->second;
    NodeId id = static_cast<NodeId>(circuit_.nodes.size());
    circuit_.nodes.push_back(Node{frame.instance, name});
    frame.nodes.emplace(key_, id);
    return id;
}

// The port `port` of the new instance of `def` (its level is `frame`, its
// line `line_name`) is the node `outer`
void Elaborator::join_port(Frame& frame, const SubcktDef& def, string_view port, NodeId outer,
                           string_view line_name) {
    lower_into(key_, port);
    if (!is_ground(key_)) {
        frame.nodes[key_] = outer;
    } else if (outer != kGround) {
        // (inside the subckt, the name is the ground whatever the line gives)
        add_problem(false, line_name,
                    "the port " + quoted(port) + " of subckt " + quoted(def.name()) +
                        " is the ground: the node " + quoted(circuit_.node_name(outer)) +
                        " of the line is not joined to it");
    }
}

// Finds the voltage sources that control `device`, an F or H line of the
// level of `frame`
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

// Finds the two inductors of `device`, a K line of the level of `frame`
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

// A problem of the line `name` of the level being read (`name` empty: of
// the whole circuit)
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

// A line that the walk cannot follow: an X line, or an `.if` block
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

// The value of `value`, computed with the parameters of the level being
// read. False, with an error of `line` that names the value `what`, when
// it cannot be computed.
bool Elaborator::compute(const ElementLine& line, ValueRef value, string_view what, double& out) {
    EvalResult result = scope().eval(value);
    if (!result.ok) {
        error(line, std::string(what) + ": " + result.error.message());
        return false;
    }
    out = result.value;
    return true;
}

// The `m` of a line whose parameters are `params` (the last one), computed
// in `scope`; 1 without one
double Elaborator::multiplier(const ElementLine& line, const std::vector<KeyValue>& params,
                              const ParamScope& scope) {
    double m = 1;
    for (const KeyValue& kv : params) {
        if (!equals_ignore_case(line.text(kv.key), "m")) continue;
        EvalResult result = scope.eval(value_ref(*line.file, kv.value));
        if (result.ok) {
            m = result.value;
        } else {
            error(line, "M: " + result.error.message());
        }
    }
    return m;
}

// Fills what every device has: the line and the instance of `device`, a
// device of `line`; its parameters, which are the values placed since the
// last device and then `params`; and its multiplier.
void Elaborator::finish(Device& device, const ElementLine& line,
                        const std::vector<KeyValue>& params) {
    device.line = &line;
    device.instance = frames_.back().instance;
    device.params.first = circuit_.params.size();
    double m = 1;
    auto add = [&](string_view name, ValueRef value) {
        double number = 0;
        if (!compute(line, value, name, number)) return;
        circuit_.params.push_back(Param{name, number});
        if (equals_ignore_case(name, "m")) m = number;
    };
    for (const auto& placed : placed_) add(placed.first, placed.second);
    placed_.clear();
    for (const KeyValue& kv : params) add(line.text(kv.key), value_ref(*line.file, kv.value));
    device.params.count = static_cast<std::uint32_t>(circuit_.params.size() - device.params.first);
    device.m = circuit_.instances[device.instance].m * m;
}

// ------------------------------------------------------------- model cards

// Whether `name` is a model of the type `type` that the level being read
// can see
bool Elaborator::names_model(string_view name, ModelType type) {
    std::size_t level = 0;
    const Item<Model>* card = finder_.find(path(), name, level);
    return card != nullptr && (*card)->type == type;
}

// The ModelCard of the model `name` of `line`, which must be of the type
// `type` or `other_type`. kNoId, with an error, without such a model.
ModelId Elaborator::model(const ElementLine& line, string_view name, ModelType type,
                          ModelType other_type) {
    std::size_t level = 0;
    const Item<Model>* card = finder_.find(path(), name, level);
    if (card == nullptr) {
        error(line, "no model " + quoted(name));
        return kNoId;
    }
    if ((*card)->type != type && (*card)->type != other_type) {
        error(line, "the model " + quoted(name) + " is of the type " +
                        quoted(card->text((*card)->type_text)) + ", which this line cannot use");
        return kNoId;
    }
    return card_id(line, *card, level);
}

// The ModelCard of `card`, a card of the level `level` of the path, for a
// device of `line`
ModelId Elaborator::card_id(const ElementLine& line, const Item<Model>& card, std::size_t level) {
    auto known = cards_[level].find(&card);
    if (known != cards_[level].end()) return known->second;

    const ParamScope& scope_of_card = *path()[level].scope;
    Slice params;
    params.first = circuit_.params.size();
    for (const KeyValue& kv : card->params) {
        string_view key = card.text(kv.key);
        EvalResult result = scope_of_card.eval(value_ref(*card.file, kv.value));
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
        // (a card of the top level has one set of values)
        id = static_cast<ModelId>(circuit_.models.size());
        circuit_.models.push_back(ModelCard{&card, params});
    } else {
        id = shared_card(card, params);
    }
    cards_[level].emplace(&card, id);
    return id;
}

// The ModelCard of `card` with the values `params`, the last ones of
// Circuit::params: one that has the same values already (then `params`
// are taken away), or a new one
ModelId Elaborator::shared_card(const Item<Model>& card, Slice params) {
    // A hash of the card and of its values (FNV-1a, one number at a time)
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
            // (the same name: a parameter that failed is in neither list)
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
