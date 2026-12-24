// What the output lines and the measures of a deck read. The rules are those that HSPICE
// P-2019.06 has: the names in the comments are decks of tests/hspice/outputs.txt. A function is
// not checked: HSPICE has some hundred of them, by the type of the element and the level of its
// model (`out_mos_gm`).
#include "elab/output_plans.h"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "elab/circuit_names.h"
#include "elab/problem_list.h"
#include "netlist/level_nets.h"
#include "netlist/level_walk.h"
#include "parse/outputs.h"
#include "text/chars.h"
#include "text/command_names.h"
#include "text/name_set.h"
#include "text/number_text.h"

namespace spice {

namespace {

using std::string;
using std::string_view;

// ----------------------------------------------------------------- names

// Finds what an output names in the circuit, as HSPICE does. What is in an X line that makes no
// instance is not known: a name there counts as found, and the line has a problem of its own.
class NameFinder {
  public:
    // `top`: the cell of the top level
    NameFinder(const Circuit& circuit, CellId top)
        : circuit_(circuit), top_(top), names_(circuit) {}

    bool has_node(string_view name);
    bool has_device(string_view name) {
        return names_.find_device(top_, name, way_) != nullptr || is_in_black_box(name);
    }
    bool has_instance(string_view name) {
        return names_.find_instance(top_, name, way_) || is_black_box(name);
    }
    bool has_port(string_view name); // `x1.p`, of an instance `x1`

  private:
    // An X line that makes no instance
    bool is_black_box(string_view name) {
        const Device* device = names_.find_device(top_, name, way_);
        return device != nullptr && device->line->kind() == RecordKind::SubcktCall;
    }
    bool is_in_black_box(string_view name) {
        return any_start(name, [&](string_view start, string_view) { return is_black_box(start); });
    }
    // Whether `f` is true for `x1` and `x2.n`, or `x1.x2` and `n`, of `x1.x2.n`
    template <class F>
    static bool any_start(string_view name, F f) {
        for (std::size_t k = name.find('.'); k != string_view::npos; k = name.find('.', k + 1)) {
            if (f(name.substr(0, k), name.substr(k + 1))) return true;
        }
        return false;
    }

    const Circuit& circuit_;
    const CellId top_;
    CircuitNames names_;
    Way way_; // of the last look-up
};

// `x1.0` and a `.global` net in `x1` are found too, also where no line of `x1` has them
// (`out_names_found`). `x1.gnd` is not (`out_names_not_found`).
bool NameFinder::has_node(string_view name) {
    NodeId node = kNoId;
    return names_.find_node(top_, name, way_, node) || is_in_black_box(name) ||
           any_start(name, [&](string_view instance, string_view rest) {
               return names_.shared_node(rest) != kNoId && has_instance(instance);
           });
}

bool NameFinder::has_port(string_view name) {
    const std::size_t dot = name.rfind('.');
    if (dot == string_view::npos || dot == 0) return false; // no instance before it
    if (!names_.find_instance(top_, name.substr(0, dot), way_)) return is_in_black_box(name);
    const std::vector<string_view> ports = port_names(circuit_.cells[way_.back()->cell].def);
    return std::any_of(ports.begin(), ports.end(), [&](string_view port) {
        return same_name(port, name.substr(dot + 1));
    });
}

// ----------------------------------------------------------------- lines

// Reads the lines, one after the other. A reader that returns false has added a problem.
class Planner {
  public:
    Planner(const Netlist& netlist, const TopLevel& top, const Circuit& circuit, CellId top_cell)
        : netlist_(netlist), top_(top), names_(circuit, top_cell) {
        simulated_.is_result = [this](string_view name) { return results_.has(name); };
        simulated_.is_output = [this](string_view function, string_view name) {
            return is_known_output(function, name);
        };
    }

    OutputPlans run();

  private:
    using Kind = OutputProblem::Kind;
    // Both return false. With `lose`, HSPICE goes on, and `lost_` says without what.
    bool add(Kind kind, const string& message);
    bool lose(Kind kind, const string& message);

    void results(const std::vector<const RunLine*>& lines);
    void bodies();

    // The lines
    bool analysis(Span word);
    void output(const Output& line);
    void measure(const Measure& line);

    // Their parts
    bool variable(const OutputVariable& written, PlanVariable& read);
    bool number(const KeyValue& kv, MeasurePlan::Part& part);
    // The number of a value, or its text when only the simulation has the number. `outputs`:
    // what the text reads of the simulation.
    bool eval(const Value& value, double& number, string& expression,
              std::vector<string>& outputs);
    bool is_known_output(string_view function, string_view name);
    bool has_names(string_view function, const std::vector<string_view>& names);

    const Netlist& netlist_;
    const TopLevel& top_;
    NameFinder names_;
    SimulatedNames simulated_;
    // The labels of the outputs and the results of the measures. An expression can read those
    // of a later line too (`out_par_names`, `meas_numbers`).
    NameSet results_;
    std::unordered_map<string, const RunLine*> last_with_; // the last measure of each result
    // A name that nothing has is one problem, that of the first line with it
    struct Unknown {
        std::size_t problem = 0;       // its place in `out_.problems`
        std::size_t more_lines = 0;
        const RunLine* last = nullptr; // with the name
    };
    std::unordered_map<string, Unknown> unknown_; // by the message in lower case
    string last_; // the analysis of a line that names none (see `analysis`)
    // Of the line being read
    const RunLine* line_ = nullptr;
    string analysis_;
    const char* lost_ = "";
    OutputPlans out_;
};

OutputPlans Planner::run() {
    const std::vector<const RunLine*> lines =
        in_order(netlist_.top, top_.active.branches, &Level::run_lines, &BlockPlace::run_lines);
    results(lines);
    const bool has_tran = std::any_of(lines.begin(), lines.end(), [](const RunLine* line) {
        return line->kind() == RecordKind::Analysis &&
               line->analysis().kind == Analysis::Kind::Tran;
    });
    if (has_tran) last_ = "tran"; // (see `analysis`)
    for (const RunLine* line : lines) {
        line_ = line;
        if (line->kind() == RecordKind::Output) {
            output(line->output());
        } else if (line->kind() == RecordKind::Measure) {
            measure(line->measure());
        } else if (line->analysis().kind != Analysis::Kind::Op &&
                   line->analysis().kind != Analysis::Kind::Temp) {
            last_ = command_of(line->text(line->analysis().name));
        }
    }
    bodies();
    for (const auto& [message, name] : unknown_) {
        if (name.more_lines == 0) continue;
        out_.problems[name.problem].message += "; " + std::to_string(name.more_lines) +
                                               (name.more_lines == 1 ? " more line names it"
                                                                     : " more lines name it");
    }
    return std::move(out_);
}

bool Planner::add(Kind kind, const string& message) {
    const string line = line_at(line_->file->text, line_->name().start);
    out_.problems.push_back({line_, kind, ticked(line) + ": " + message});
    return false;
}

bool Planner::lose(Kind kind, const string& message) {
    const string text = message + ": " + lost_;
    if (kind != Kind::UnknownName) return add(kind, text);
    const auto [known, is_new] = unknown_.try_emplace(ascii_lower(message));
    Unknown& name = known->second;
    if (is_new) {
        name.problem = out_.problems.size();
        add(kind, text + can_define_it(netlist_));
    } else if (name.last != line_) {
        ++name.more_lines;
    }
    name.last = line_;
    return false;
}

void Planner::results(const std::vector<const RunLine*>& lines) {
    for (const RunLine* line : lines) {
        line_ = line;
        if (line->kind() == RecordKind::Output) {
            for (const OutputVariable& v : line->output().variables) {
                if (v.label.is_set()) results_.add(line->text(v.label));
            }
        } else if (line->kind() == RecordKind::Measure) {
            const string_view name = line->text(line->measure().result);
            results_.add(name);
            const RunLine*& last = last_with_[ascii_lower(name)];
            const string_view other =
                last == nullptr ? name : last->text(last->measure().result);
            if (other != name) { // (`meas_name_twice_case`)
                add(Kind::Rejected, "another measure has the result " + ticked(other) +
                                        ": HSPICE stops at a second one in another letter case");
            } else if (last != nullptr) { // (`meas_not_found`)
                line_ = last;
                add(Kind::Warning, "a later measure has the same result " + ticked(name) +
                                       ": HSPICE ignores this one");
            }
            last = line;
        }
    }
}

// HSPICE reads the lines in the body of a subckt in each instance (`out_in_a_body`).
void Planner::bodies() {
    const auto lines_of = [this](const Level& level) {
        for (const RunLine& line : level.run_lines) {
            line_ = &line;
            add(Kind::Warning, "in the body of a subckt, HSPICE reads the line in each instance: "
                               "it is not read here");
        }
    };
    for_each_branch(netlist_.top, [&](const Level& level) {
        for (const SubcktDef& def : level.subckts) for_each_level(def.body, lines_of);
    });
}

// The analysis whose results the line reads: its word, else the last `.dc`, `.ac` or `.tran`
// before it, else the `.tran` of the deck (`out_which_analysis`)
bool Planner::analysis(Span word) {
    analysis_ = word.is_set() ? ascii_lower(line_->text(word)) : last_;
    // (`out_no_analysis`)
    return !analysis_.empty() ||
           add(Kind::Warning,
               "no `.dc`, `.ac` or `.tran` line is before it: HSPICE ignores the line");
}

void Planner::output(const Output& line) {
    if (!analysis(line.analysis)) return;
    OutputPlan plan;
    plan.line = line_;
    plan.command = command_of(line_->text(line.name));
    plan.analysis = analysis_;
    lost_ = "HSPICE leaves the output out";
    for (const OutputVariable& v : line.variables) {
        PlanVariable read;
        if (variable(v, read)) plan.variables.push_back(std::move(read));
    }
    if (!plan.variables.empty()) out_.outputs.push_back(std::move(plan));
}

void Planner::measure(const Measure& line) {
    const string_view result = line_->text(line.result);
    if (last_with_.at(ascii_lower(result)) != line_) return; // (see `results`)
    if (!analysis(line.analysis)) return;
    const std::size_t end = analysis_.find("_cont");
    if (end != string::npos) analysis_.resize(end);
    if (analysis_ == "op" && line.parts[0].kind != MeasurePart::Kind::Param) { // (`meas_op`)
        add(Kind::Rejected, "a `.meas op` takes only `param=`");
        return;
    }
    MeasurePlan plan;
    plan.line = line_;
    plan.analysis = analysis_;
    plan.is_continuous = end != string::npos;
    plan.result = result;
    for (const MeasurePart& part : line.parts) {
        MeasurePlan::Part& read = plan.parts.emplace_back();
        read.kind = part.kind;
        lost_ = "the measure fails";
        for (const OutputVariable& v : part.variables) {
            if (!variable(v, read.variables.emplace_back())) return;
        }
        lost_ = "HSPICE ignores the measure";
        for (const KeyValue& kv : part.params) {
            if (!number(kv, read)) return;
        }
    }
    out_.measures.push_back(std::move(plan));
}

// ----------------------------------------------------------------- parts

bool Planner::variable(const OutputVariable& written, PlanVariable& read) {
    if (written.label.is_set()) read.label = line_->text(written.label);
    if (written.function.is_set()) read.function = line_->text(written.function);
    for (Span name : written.names) read.names.push_back(line_->text(name));
    if (written.expression.is_set()) {
        double number = 0;
        std::vector<string> outputs;
        if (!eval(written.expression, number, read.expression, outputs)) return false;
        if (read.expression.empty()) read.expression = exact_text(number);
        return true;
    }
    if (read.names.empty() && !is_output_word(read.function)) { // (`meas_not_found`)
        return lose(Kind::Warning, ticked(read.function) + " is no output");
    }
    return has_names(read.function, read.names);
}

bool is_edge(string_view key) { return is_one_of(key, {"rise", "fall", "cross"}); }

// Of a key that is given twice the last one counts, and so does the last one of the edges
// (`meas_numbers`).
bool Planner::number(const KeyValue& kv, MeasurePlan::Part& part) {
    MeasureNumber n;
    n.name = kv.key.is_set() ? ascii_lower(line_->text(kv.key)) : "val";
    const string_view text = kv.value.is_expr() ? line_->text(kv.value.text()) : string_view();
    if (n.name == "reverse") {
        n.value = 1;
    } else if (n.name == "td" && equals_ignore_case(text, "trig")) {
        n.expression = "trig";
    } else if (is_edge(n.name) && equals_ignore_case(text, "last")) {
        n.value = -1; // also where a parameter has the name `last` (`meas_edges`)
    } else {
        std::vector<string> outputs;
        if (!eval(kv.value, n.value, n.expression, outputs)) return false;
        if (n.name == "param" && !outputs.empty()) { // (`meas_not_found`)
            add(Kind::Warning, "HSPICE takes the last point of what a `param=` reads of the "
                               "simulation");
        }
    }
    if (is_edge(n.name) && n.expression.empty()) { // (`meas_edges`)
        const double given = std::exchange(n.value, std::trunc(n.value));
        if (n.value == 0 || n.value < -2) {
            n.value = 1;
            add(Kind::Warning, "HSPICE takes " + ticked(n.name + "=1") + " for " +
                                   ticked(n.name + "=" + short_number(given)));
        }
    }
    std::vector<MeasureNumber>& all = part.numbers;
    all.erase(std::remove_if(all.begin(), all.end(),
                             [&](const MeasureNumber& other) {
                                 return other.name == n.name ||
                                        (is_edge(other.name) && is_edge(n.name));
                             }),
              all.end());
    all.push_back(std::move(n));
    return true;
}

bool Planner::eval(const Value& value, double& number, string& expression,
                   std::vector<string>& outputs) {
    const EvalResult result = top_.scope.eval_for_output(value_ref(*line_->file, value),
                                                         simulated_, expression, outputs);
    number = result.value;
    const EvalError& error = result.error;
    if (!result.ok) {
        switch (error.kind) {
        case EvalError::Kind::Undefined: // (`out_par_not_found`, `meas_not_found`)
            return lose(Kind::UnknownName, error.message());
        case EvalError::Kind::UnknownFunction: // (`out_par_unknown_function`)
            return add(netlist_.has_encrypted ? Kind::Warning : Kind::Rejected,
                       error.message() + can_define_it(netlist_));
        case EvalError::Kind::Fault: return add(Kind::BadText, error.message());
        default: return add(Kind::Rejected, error.message());
        }
    }
    for (const string_view output : outputs) { // `v(a,b)`
        const std::size_t open = output.find('(');
        std::vector<string_view> names;
        std::size_t at = open + 1, end = 0;
        while ((end = output.find_first_of(",)", at)) != string::npos) {
            names.push_back(output.substr(at, end - at));
            at = end + 1;
        }
        if (!has_names(output.substr(0, open), names)) return false;
    }
    return true;
}

// Whether HSPICE knows `gmo` in the expression `gmo(m1)*2`. The values of an element are
// functions for the names of elements only (`out_par_no_element`); the others stay outputs
// (`out_par_not_found`).
bool Planner::is_known_output(string_view function, string_view name) {
    return is_one_of(function, {"p", "isub", "i1", "i2", "i3", "i4", "id", "ig", "is", "ib", "ic",
                                "ie", "vt", "it"}) ||
           names_.has_device(name) || names_.has_instance(name);
}

// Whether the circuit has what `function` reads (`out_names_found`, `out_names_not_found`)
bool Planner::has_names(string_view function, const std::vector<string_view>& names) {
    const bool is_ac_value = is_one_of(function, {"vm", "vp", "vr", "vi", "vdb", "vt", "im", "ip",
                                                  "ir", "ii", "idb", "it"});
    const bool is_power = equals_ignore_case(function, "power");
    const bool is_ac_word = (is_output_word(function) && !is_power) || // `hertz`, `onoise(db)`
                            is_one_of(function, {"s", "y", "z", "h"}); // `s(2,1)`
    if ((is_ac_value || is_ac_word) && (analysis_ == "tran" || analysis_ == "dc")) {
        return lose(Kind::Warning, ticked(function) + " is an output of an `.ac`");
    }
    // These name no node and no element
    if (is_ac_word || is_power ||
        is_one_of(function, {"par", "str", "deriv", "integ", "tdelay"})) {
        return true;
    }
    const bool is_voltage = equals_ignore_case(function, "v") ||
                            (is_ac_value && ascii_lower(function[0]) == 'v');
    for (string_view name : names) {
        if (name.find_first_of("*?") != string_view::npos) continue; // a wildcard
        if (is_voltage) {
            if (names_.has_node(name)) continue;
            return lose(Kind::UnknownName, "the circuit has no node " + ticked(name));
        }
        if (equals_ignore_case(function, "isub")) {
            if (names_.has_port(name)) continue;
            return lose(Kind::UnknownName, ticked(name) + " is no port of an instance");
        }
        if (names_.has_instance(name)) {
            if (equals_ignore_case(function, "p")) continue;
            return lose(Kind::Warning, ticked(name) + " is an instance, which has a power only");
        }
        if (!names_.has_device(name)) {
            return lose(Kind::UnknownName, "the circuit has no element " + ticked(name));
        }
    }
    return true;
}

} // namespace

string PlanVariable::text() const {
    string out = label.empty() ? "" : string(label) + "=";
    if (!expression.empty()) {
        return out + (function.empty() ? "par" : string(function)) + "('" + expression + "')";
    }
    out += function;
    for (const string_view& name : names) {
        out += (&name == names.data() ? "(" : ",") + string(name);
    }
    return names.empty() ? out : out + ")";
}

const char* kind_name(MeasurePart::Kind kind) {
    using Kind = MeasurePart::Kind;
    switch (kind) {
    case Kind::Trig: return "trig";
    case Kind::Targ: return "targ";
    case Kind::Find: return "find";
    case Kind::When: return "when";
    case Kind::Deriv: return "deriv";
    case Kind::Avg: return "avg";
    case Kind::EmAvg: return "em_avg";
    case Kind::Integ: return "integ";
    case Kind::Min: return "min";
    case Kind::Max: return "max";
    case Kind::Pp: return "pp";
    case Kind::Rms: return "rms";
    case Kind::Err1: return "err1";
    case Kind::Err2: return "err2";
    case Kind::Err3: return "err3";
    case Kind::Param: return "param";
    }
    return "?";
}

OutputPlans output_plans(const Netlist& netlist, const TopLevel& top, const Circuit& circuit) {
    // (the root, or a cell that only ElabOptions::unreached reads)
    const auto cell = std::find_if(circuit.cells.begin(), circuit.cells.end(),
                                   [](const Cell& c) { return c.def == nullptr; });
    if (cell == circuit.cells.end()) return {};
    const auto id = static_cast<CellId>(cell - circuit.cells.begin());
    return Planner(netlist, top, circuit, id).run();
}

} // namespace spice
