#include "elab/elaborator.h"

#include <utility>

#include "elab/analysis_plans.h"
#include "elab/cell_contents.h"
#include "elab/output_plans.h"
#include "hier/instance.h"
#include "hier/roots.h"
#include "models/instance_nodes.h"
#include "netlist/connect.h"
#include "netlist/level_nets.h"
#include "netlist/level_walk.h"
#include "parse/records.h"
#include "text/chars.h"
#include "text/digest.h"
#include "text/name_set.h"
#include "text/number_text.h"

namespace spice {

namespace {

using std::string_view;

// Whether HSPICE reads voltages and currents in the value (decks
// `rcl_output_var`, `p_z0_voltage`)
bool takes_expression(RecordKind kind, const ElementValue& value) {
    switch (kind) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor:
    case RecordKind::Port:
    case RecordKind::Multiport: return true;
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
// `pass_div_zero_unread`, `eff_body_time`).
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

// What a level and its active `.if` branches define twice, which HSPICE rejects (decks
// `model_if_twice`, `model_two_ifs`, `subckt_if_twice`, `data_if_twice`). Two in the same list of
// statements are for the netlist (`duplicate_model`, ...).
void add_defined_twice(const PathLevel& level, std::vector<ElabProblem>& problems) {
    using Kind = ElabProblem::Kind;
    NameSet models, subckts, data;
    const auto define = [&](NameSet& known, Kind kind, const char* command, const SourceFile* file,
                            Span name, bool is_new_list) {
        const string_view text = text_of(file->text, name);
        if (is_new_list && known.has(text)) {
            problems.push_back(problem_at(
                kind, true, file, name,
                std::string("another ") + command +
                    " of this name is read at the same level, which HSPICE rejects"));
            problems.back().value = text;
        }
        known.add(text);
    };
    const auto read = [&](const Level& list, bool is_branch) {
        for (const Item<Model>& card : list.models) {
            define(models, Kind::DuplicateModel, "`.model`", card.file, card->name, is_branch);
        }
        for (const SubcktDef& def : list.subckts) {
            define(subckts, Kind::DuplicateSubckt, "`.subckt`", def.file, def.def->name, is_branch);
        }
        for (const Item<Data>& block : list.data) {
            define(data, Kind::DuplicateData, "`.data`", block.file, block->name, is_branch);
        }
    };
    read(*level.level, false);
    for (const Level* branch : *level.branches) read(*branch, true);
}

// What is wrong with the statements of `level`, whatever its lines read
std::vector<ElabProblem> statement_problems(const PathLevel& level) {
    std::vector<ElabProblem> problems = param_problems(level);
    if (!level.branches->empty()) add_defined_twice(level, problems);
    return problems;
}

} // namespace

Elaborator::Elaborator(const Netlist& netlist, const ElabOptions& options, Circuit& circuit)
    : CellWalk(netlist, options.share_cells, options.point), netlist_(netlist),
      circuit_(circuit), max_lines_(options.max_lines), problems_(netlist),
      more_globals_(options.globals), cell_names_(circuit) {
    circuit_ = Circuit();
    for_each_level(netlist.top, [&](const Level& level) { max_lines_ += level.elements.size(); });
    EvalResult temper = top().scope.get("temper");
    if (temper.ok) circuit_.temperature = temper.value;
    circuit_.nominal_temperature = top().tnom;
    // Whatever the root: HSPICE evaluates the parameters of the top level.
    for (ElabProblem& problem : statement_problems(level_of(top(), netlist))) {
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
        for (ElabProblem& problem : statement_problems(path().back())) {
            level_problem(std::move(problem));
        }
    }
    connect();
    if (is_root) {
        for (string_view port : port_names(frame.cell.def)) (void)node(port);
        return;
    }
    // NOLINTNEXTLINE(clang-analyzer-core*): only the root can have no definition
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

// HSPICE rejects a multiplier of zero or less, where an instance reads it (decks `elem_m_zero`,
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
                  "the file " + ticked(line.file->path) +
                      " is included twice in this level, so each of its lines is there twice, "
                      "which HSPICE rejects");
            continue;
        }
        std::string which = "line " + std::to_string(at.line);
        if (first.file != line.file) which += " of " + ticked(first.file->path);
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

void Elaborator::failed_condition(const ConditionError& failed) {
    const Pos at = failed.block->pos;
    statement_problem(Kind::Condition, true, failed.block->file, Span(at.start, at.start, at.line),
                      "the `.if` condition " + ticked(failed.condition) +
                          " cannot be computed (" + failed.error.message() +
                          "): the lines of its block are left out");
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

// The same of a value that can be a word (`nodemap=i1o1`), so that one with no number is
// no error
void Elaborator::add_param_or_word(Device& device, const ElementValue& value) {
    std::string expression;
    if (scope().eval_for_simulator(value.value, expression).ok) {
        add_param(device, value);
    } else {
        device.expressions.push_back(Expression{value.name, std::string(value.value.expr)});
    }
}

void Elaborator::add_key(Device& device, const ElementValue& value) {
    can_be_word(*device.line, value.name) ? add_param_or_word(device, value)
                                          : add_param(device, value);
}

// ------------------------------------------------------------- model cards

// The model `name` of a line other than a MOSFET
ModelId Elaborator::model(const ElementLine& line, string_view name) {
    const LineCard found = line_card(path(), line, name);
    if (found.status == LineCard::Status::Found) {
        if (line.kind() == RecordKind::Inductor && inductor_level_wrong(*found.card)) {
            error(Kind::InductorLevel, line,
                  "the `level` of the model " + ticked(name) +
                      " is not 3, which HSPICE needs for an inductor");
        }
        return card_id(line, *found.card, found.level);
    }
    error(found.card == nullptr ? Kind::MissingModel : Kind::WrongModel, line,
          missing_card_message(line, name, found));
    return no_card(line, name);
}

// `1`, or `(1)`: the only forms of the `level` of a card (decks `mdl_level_*`)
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
        } else if (takes_lists_and_words(card->type)) {
            made.words.push_back(Expression{key, std::string(card.text(kv.value.text()))});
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
    if (is_new) circuit_.models.push_back(ModelCard{nullptr, name, {}, {}});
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
