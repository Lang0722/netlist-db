// What the analysis lines of a deck run. The rules are those that HSPICE P-2019.06 has: the
// names in the comments are decks of tests/hspice/ (analyses.txt, sweeps.txt).
#include "elab/analysis_plans.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string_view>
#include <utility>

#include "elab/problem_list.h"
#include "hier/path.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice {

namespace {

using std::string;
using std::string_view;

// A stop is met when it is no more than this part of a step away (`dc_last_a` to `dc_last_f`).
constexpr double kNearStop = 1e-6;
// The part of an interval that its step can be longer, for the rounding of `6n-4n`
constexpr double kRounding = 1e-9;
// The runs of one `monte=list(...)`: they are kept one by one.
constexpr double kMaxListedRuns = 1e6;

// A count of points, rounded down
Count whole(double x) { return x < 0x1p64 ? static_cast<Count>(x) : kCountOverflow; }

// Reads the lines, one after the other. Each reader returns false at an error, which it adds to
// the problems.
class Planner {
  public:
    Planner(const Netlist& netlist, const TopLevel& top)
        : netlist_(netlist), top_(top), paths_(netlist, top) {}

    AnalysisPlans run();

  private:
    void warning(const string& message) { add(AnalysisProblem::Kind::Warning, message); }
    bool error(const string& message) { return add(AnalysisProblem::Kind::Rejected, message); }
    // False
    bool add(AnalysisProblem::Kind kind, const string& message) {
        const string line = line_at(line_->file->text, (*line_)->name.start);
        out_.problems.push_back({line_, kind, ticked(line) + ": " + message});
        return false;
    }

    bool number(const SourceFile& file, const Value& value, double& x);
    bool numbers(const std::vector<Value>& values, std::vector<double>& out);

    // The lines
    void temp(const Analysis& line);
    bool op(const Analysis& line, AnalysisPlan& plan);
    bool tran(const Analysis& line, AnalysisPlan& plan);
    bool intervals(const std::vector<double>& numbers, AnalysisPlan& plan);
    bool loops(const Analysis& line, AnalysisPlan& plan);

    // One loop. `kind`: what the first loop of an `.ac` (Frequency) and of a `.tran data=`
    // (Time) gives; else Parameter.
    bool loop(const Sweep& sweep, LoopVariable::Kind kind, Loop& loop);
    bool steps(const std::vector<double>& numbers, Loop& loop);
    bool lin(const std::vector<double>& numbers, Loop& loop);
    bool decades(const std::vector<double>& numbers, const Sweep& sweep, bool ends_at_stop,
                 Loop& loop);
    bool data(const Sweep& sweep, LoopVariable::Kind kind, Loop& loop);
    bool monte(const Sweep& sweep, Loop& loop);
    bool listed_runs(const Sweep& sweep, Loop& loop);

    LoopVariable variable(string_view name);
    LoopVariable column(string_view name, bool is_first);
    bool is_parameter(string_view name) const {
        return top_.scope.defines(name) && !equals_ignore_case(name, "temper");
    }
    const Item<Data>* data_block(string_view name) const;

    const Netlist& netlist_;
    const TopLevel& top_;
    PathFinder paths_;
    const Item<Analysis>* line_ = nullptr; // being read
    bool has_op_ = false;
    AnalysisPlans out_;
};

AnalysisPlans Planner::run() {
    for (const Item<Analysis>* item : in_order(netlist_.top, top_.active.branches,
                                               &Level::analyses, &BlockPlace::analyses)) {
        line_ = item;
        const Analysis& line = **item;
        AnalysisPlan plan;
        plan.line = item;
        bool is_read = false;
        switch (line.kind) {
        case Analysis::Kind::Temp: temp(line); break;
        case Analysis::Kind::Op: is_read = op(line, plan); break;
        case Analysis::Kind::Dc:
        case Analysis::Kind::Ac: is_read = loops(line, plan); break;
        case Analysis::Kind::Tran: is_read = tran(line, plan) && loops(line, plan); break;
        }
        if (is_read) out_.plans.push_back(std::move(plan));
    }
    if (out_.temperatures.empty()) {
        out_.temperatures.push_back(top_.scope.get("temper").value);
    }
    return std::move(out_);
}

bool Planner::number(const SourceFile& file, const Value& value, double& x) {
    const EvalResult result = top_.scope.eval(value_ref(file, value));
    x = result.value;
    if (result.ok) return true;
    using Kind = AnalysisProblem::Kind;
    const EvalError& e = result.error;
    if (e.kind == EvalError::Kind::Undefined || e.kind == EvalError::Kind::UnknownFunction) {
        return add(netlist_.has_encrypted ? Kind::Warning : Kind::Rejected,
                   e.message() + can_define_it(netlist_));
    }
    return add(e.kind == EvalError::Kind::Fault ? Kind::BadText : Kind::Rejected, e.message());
}

bool Planner::numbers(const std::vector<Value>& values, std::vector<double>& out) {
    for (const Value& value : values) {
        double x = 0;
        if (!number(*line_->file, value, x)) return false;
        out.push_back(x);
    }
    return true;
}

// ----------------------------------------------------------------- lines

// Each temperature once (`temp_same_twice`, `temp_list_far`)
void Planner::temp(const Analysis& line) {
    std::vector<double>& all = out_.temperatures;
    std::vector<double> given;
    (void)numbers(line.values, given);
    for (double t : given) {
        if (std::find(all.begin(), all.end(), t) == all.end()) all.push_back(t);
    }
}

// The times in their order, each once, and only those after 0 (`op_order`, `op_same`,
// `op_negative`)
bool Planner::op(const Analysis& line, AnalysisPlan& plan) {
    if (has_op_) { // (`op_two_lines`)
        warning("HSPICE uses the first `.op` line, and ignores this one");
        return false;
    }
    has_op_ = true;
    std::vector<double>& times = plan.times;
    if (!numbers(line.values, times)) return false;
    times.erase(std::remove_if(times.begin(), times.end(), [](double t) { return !(t > 0); }),
                times.end());
    std::sort(times.begin(), times.end());
    times.erase(std::unique(times.begin(), times.end()), times.end());
    return true;
}

// The numbers of the line are its steps and stops by turns. HSPICE takes the value of a key
// that it does not know for one more of them (`tran_delmax_key`), but not after `start=`
// (`tran_key_after_start_inside`).
bool Planner::tran(const Analysis& line, AnalysisPlan& plan) {
    if (line.values.empty()) return true; // `data=`
    std::vector<double> given;
    if (!numbers(line.values, given)) return false;
    bool has_start = false;
    for (const KeyValue& kv : line.params) {
        const string_view key = line_->text(kv.key);
        if (is_one_of(key, {"runlvl", "tempvec"})) continue; // (stay as written)
        double x = 0;
        if (!number(*line_->file, kv.value, x)) return false;
        if (equals_ignore_case(key, "start")) { // the last one counts (`tran_start_twice`)
            plan.start = x;
            has_start = true;
        } else if (has_start) {
            warning("HSPICE ignores " + ticked(string(key) + "=") + " after `start=`");
        } else {
            given.push_back(x);
        }
    }
    // Without `start=`, a third number below the stop is the start when no interval follows it
    // (`rn_tran_three`, `rn_tran_four`).
    const std::size_t count = given.size();
    const double stop = given[1];
    const bool is_below = count > 2 && given[2] < stop;
    if (!has_start && is_below && (count == 3 || (count == 4 && given[3] < stop))) {
        plan.start = given[2];
        given.resize(2);
        warning(count == 3 ? "HSPICE takes the third number for `start=`"
                           : "HSPICE takes the third number for `start=`, and ignores the fourth");
    } else if (count == 3) { // (`tran_three_start_end`; `tran_three_large`: past the stop)
        warning(is_below ? "HSPICE ends the run at the third number, though it says that it "
                           "ignores the number"
                         : "HSPICE ignores the third number");
    }
    plan.start = std::max(plan.start, 0.0); // (`tran_start_negative`)
    return intervals(given, plan);
}

bool Planner::intervals(const std::vector<double>& numbers, AnalysisPlan& plan) {
    // An odd last number is the time where the run ends (`tran_five`, `tran_three_start_end`).
    const double end = numbers.size() % 2 == 0 ? std::numeric_limits<double>::infinity()
                                               : std::max(numbers.back(), 0.0);
    double from = 0;
    for (std::size_t k = 0; k + 1 < numbers.size(); k += 2) {
        const double step = numbers[k];
        const double stop = numbers[k + 1];
        if (!(step > 0)) return error("the step " + short_number(step) + " is not above 0");
        if (!(stop > from)) {
            return error("the interval ends at " + short_number(stop) + ", not after " +
                         short_number(from));
        }
        if (step > (stop - from) * (1 + kRounding)) {
            return error("the step " + short_number(step) + " is longer than its interval, " +
                         short_number(stop - from));
        }
        if (k == 0 || from < end) plan.intervals.push_back({step, std::min(stop, end)});
        from = stop;
    }
    if (!(plan.start < from)) {
        return error("the start " + short_number(plan.start) + " is not before the end, " +
                     short_number(from));
    }
    if (plan.start > end) { // (`tran_three_start_before`, `tran_end_start`)
        warning("the run ends at " + short_number(end) + ", before its start: no results");
    }
    return true;
}

bool Planner::loops(const Analysis& line, AnalysisPlan& plan) {
    for (const Sweep& sweep : line.sweeps) {
        LoopVariable::Kind kind = LoopVariable::Kind::Parameter;
        if (&sweep == &line.sweeps.front()) {
            if (line.kind == Analysis::Kind::Ac) kind = LoopVariable::Kind::Frequency;
            const bool has_times = line.kind == Analysis::Kind::Tran && line.values.empty();
            if (has_times) kind = LoopVariable::Kind::Time;
        }
        plan.loops.emplace_back();
        plan.loops.back().line = &sweep;
        if (!loop(sweep, kind, plan.loops.back())) return false;
    }
    return true;
}

// ----------------------------------------------------------------- loops

bool Planner::loop(const Sweep& sweep, LoopVariable::Kind kind, Loop& loop) {
    switch (sweep.kind) {
    case Sweep::Kind::Data: return data(sweep, kind, loop);
    case Sweep::Kind::Monte: return monte(sweep, loop);
    case Sweep::Kind::Runs: return listed_runs(sweep, loop);
    case Sweep::Kind::Optimize: return true;
    default: break;
    }
    std::vector<double> given;
    if (!numbers(sweep.values, given)) return false;
    const bool has_name = kind == LoopVariable::Kind::Parameter;
    loop.variables.emplace_back();
    loop.variables[0].kind = kind;
    if (has_name) loop.variables[0] = variable(line_->text(sweep.name));
    switch (sweep.kind) {
    case Sweep::Kind::Step: return steps(given, loop);
    case Sweep::Kind::Lin: return lin(given, loop);
    case Sweep::Kind::Points:
        loop.points = given.size();
        loop.rows = std::move(given);
        return true;
    default: return decades(given, sweep, /*ends_at_stop=*/has_name, loop);
    }
}

// `start stop step`: from the start to the stop, whatever the sign of the step is (`dc_back`,
// `dc_back_negative`)
bool Planner::steps(const std::vector<double>& numbers, Loop& loop) {
    const double start = numbers[0], stop = numbers[1], step = std::fabs(numbers[2]);
    if (step == 0) return error("the step is 0"); // also from a value to itself
    loop.first = start;
    loop.step = stop < start ? -step : step;
    loop.points = add_counts(whole((stop - start) / loop.step + kNearStop), 1);
    const double last = start + loop.step * static_cast<double>(loop.points - 1);
    loop.last = stop < start ? std::max(last, stop) : std::min(last, stop);
    return true;
}

// `np start stop`: up from the smaller one (`dc_lin_back`, `dc_lin_one_back`). `np` can have a
// fraction, which makes the steps smaller (`dc_lin_fraction`).
bool Planner::lin(const std::vector<double>& numbers, Loop& loop) {
    const double np = numbers[0];
    const auto [low, high] = std::minmax(numbers[1], numbers[2]);
    if (!(np >= 1)) return error("fewer than 1 point");
    loop.points = whole(np);
    loop.first = low;
    loop.step = np > 1 ? (high - low) / (np - 1) : 0;
    const double steps = std::floor(np) - 1;
    loop.last = steps > 0 && steps == np - 1 ? high : low + loop.step * steps;
    return true;
}

// `dec np start stop` or `oct ...`: up from the smaller one (`dc_dec_back`, `ac_back`). In a
// `.dc` or after `sweep` the last point is the stop (`dc_dec_uneven`); the frequencies of an
// `.ac` go past it (`ac_dec_uneven`).
bool Planner::decades(const std::vector<double>& numbers, const Sweep& sweep, bool ends_at_stop,
                      Loop& loop) {
    const bool is_dec = sweep.kind == Sweep::Kind::Dec;
    const double np = numbers[0];
    const auto [low, high] = std::minmax(numbers[1], numbers[2]);
    if (!(np >= 1)) return error("fewer than 1 point");
    if (!(low > 0)) {
        return error(string(is_dec ? "`dec`" : "`oct`") + " needs a start above 0");
    }
    loop.base = is_dec ? 10 : 2;
    loop.per_base = np;
    loop.first = low;
    const double steps = np * (is_dec ? std::log10(high / low) : std::log2(high / low));
    loop.points = add_counts(whole(std::ceil(steps - kNearStop)), 1);
    loop.last = low * std::pow(loop.base, static_cast<double>(loop.points - 1) / np);
    if (ends_at_stop) loop.last = std::min(loop.last, high);
    return true;
}

// `data=name`. The first column can be the temperature, the frequency or the time; each other
// one is a parameter (`data_temp`, `ac_data_second`, `dc_data_two`).
bool Planner::data(const Sweep& sweep, LoopVariable::Kind kind, Loop& loop) {
    const string_view name = line_->text(sweep.name);
    const Item<Data>* block = data_block(name);
    if (block == nullptr) return error("no `.data` block has the name " + ticked(name));
    loop.block = block;
    const Data& data = **block;
    std::vector<string_view> names;
    for (Span param : data.params) names.push_back(block->text(param));
    for (const DataFile& file : data.files) {
        // (the files of a `MER` block have the same columns)
        if (data.kind == Data::Kind::Merge && !names.empty()) break;
        for (const auto& [param, place] : file.columns) names.push_back(block->text(param));
    }
    loop.rows = data.numbers;
    for (const Value& value : data.expressions) {
        double x = 0;
        if (!number(*block->file, value, x)) return false;
        loop.rows.push_back(x);
    }
    loop.points = loop.rows.size() / names.size();
    if (!data.files.empty()) warning("the rows are in files, which are not read here");
    if (kind == LoopVariable::Kind::Time) {
        // The other columns change nothing (`tran_data_param`).
        if (names.size() > 1) warning("HSPICE uses the first column alone");
        for (std::size_t k = 0; k < loop.points; ++k) loop.rows[k] = loop.rows[k * names.size()];
        loop.rows.resize(loop.points);
        names.resize(1);
        double before = -1;
        for (double time : loop.rows) { // (`tran_data_back`, `tran_data_same`)
            if (!(time >= 0 && time > before)) return error("the times do not go up from 0");
            before = time;
        }
    }
    for (string_view column_name : names) {
        const bool is_first = loop.variables.empty();
        if (is_first && kind != LoopVariable::Kind::Parameter) {
            loop.variables.emplace_back();
            loop.variables[0].kind = kind;
            loop.variables[0].name = column_name;
        } else {
            loop.variables.push_back(column(column_name, is_first));
        }
    }
    return true;
}

// The blocks of the deck have one list of names, also those in bodies (`data_in_body`).
const Item<Data>* Planner::data_block(string_view name) const {
    const auto find_in = [name](const Level& level) -> const Item<Data>* {
        for (const Item<Data>& block : level.data) {
            if (equals_ignore_case(block.text(block->name), name)) return &block;
        }
        return nullptr;
    };
    const Item<Data>* found = find_in(netlist_.top);
    for (const Level* branch : top_.active.branches) {
        if (found == nullptr) found = find_in(*branch);
    }
    std::vector<const SubcktDef*> bodies;
    for (const SubcktDef& def : netlist_.top.subckts) bodies.push_back(&def);
    for (std::size_t k = 0; found == nullptr && k < bodies.size(); ++k) {
        found = find_in(bodies[k]->body);
        for (const SubcktDef& def : bodies[k]->body.subckts) bodies.push_back(&def);
    }
    return found;
}

// `monte=count`, from `firstrun=` on. HSPICE rounds both down (`monte_fraction`,
// `monte_firstrun_fraction`).
bool Planner::monte(const Sweep& sweep, Loop& loop) {
    double count = 0, first = 1;
    if (!number(*line_->file, sweep.values[0], count)) return false;
    for (const KeyValue& kv : sweep.params) {
        const bool is_first_run = equals_ignore_case(line_->text(kv.key), "firstrun");
        if (is_first_run && !number(*line_->file, kv.value, first)) return false;
    }
    if (count <= -1) { // (`monte_negative`: one run, with the nominal values)
        warning("HSPICE ignores a `monte=` below 0");
        count = 1;
    }
    if (!(count >= 1)) return error("no run");
    if (first < 1) { // (`monte_firstrun_zero`)
        warning("HSPICE ignores a `firstrun=` below 1");
        first = 1;
    }
    loop.variables.emplace_back();
    loop.variables[0].kind = LoopVariable::Kind::Run;
    loop.points = whole(count);
    loop.first = std::floor(first);
    loop.step = 1;
    loop.last = loop.first + static_cast<double>(loop.points - 1);
    return true;
}

// `monte=list(1:3 7)`. The runs go up, and one that is given again right after itself is one
// (`monte_list_back`, `monte_list_twice`, `monte_list_overlap_end`).
bool Planner::listed_runs(const Sweep& sweep, Loop& loop) {
    loop.variables.emplace_back();
    loop.variables[0].kind = LoopVariable::Kind::Run;
    double before = 0;
    for (std::size_t k = 0; k + 1 < sweep.values.size(); k += 2) {
        double run = sweep.values[k].as_number();
        const double last = sweep.values[k + 1].as_number();
        if (run < 1) return error("the first run is 1"); // (`monte_list_zero`)
        if (run < before || last < run) return error("the runs do not go up");
        if (last - run >= kMaxListedRuns - static_cast<double>(loop.rows.size())) {
            return error("more than " + short_number(kMaxListedRuns) + " runs in a list");
        }
        if (run == before) run += 1;
        // (from the end: a large `run + 1` can be `run`)
        for (double left = last - run; left >= 0; left -= 1) loop.rows.push_back(last - left);
        before = last;
    }
    loop.points = loop.rows.size();
    return true;
}

// ----------------------------------------------------------------- names

// A V or I source, at the top level or in an instance; `temp`; else a parameter of the top
// level, also one that no line has (`dc_unknown`, `dc_resistor`, `dc_temper`). With
// `parhier=global` such a new one hides those of the subckts (`dc_local_param`).
LoopVariable Planner::variable(string_view name) {
    LoopVariable v;
    v.name = name;
    if (equals_ignore_case(name, "temp")) { // also when a parameter has the name
        v.kind = LoopVariable::Kind::Temperature;
        return v;
    }
    FoundPath found;
    PathError no_path;
    if (paths_.find_trimmed(nullptr, name, PathWant::Element, found, no_path) &&
        found.element != nullptr &&
        (found.element->kind() == RecordKind::VoltageSource ||
         found.element->kind() == RecordKind::CurrentSource)) {
        v.kind = LoopVariable::Kind::Source;
        v.source = found.element;
        for (const PathStep& step : found.steps) {
            if (step.line == nullptr) continue; // the top level
            if (!v.instance.empty()) v.instance += '.';
            v.instance += step.line->name();
        }
        return v;
    }
    if (!is_parameter(name)) {
        warning(ticked(name) + " is no V or I source and no parameter of the top level: HSPICE "
                               "takes it for a new parameter");
    }
    return v;
}

// A column of a `.data` block
LoopVariable Planner::column(string_view name, bool is_first) {
    LoopVariable v;
    v.name = name;
    if (is_one_of(name, {"temp", "temper"})) {
        if (is_first) {
            v.kind = LoopVariable::Kind::Temperature;
        } else {
            warning("the column " + ticked(name) + " is not the first one: HSPICE changes no "
                                                   "temperature");
        }
        return v;
    }
    // (`x1.m1:@:vth0` is a variable of a variation block)
    if (!is_parameter(name) && name.find(":@:") == string_view::npos) {
        warning(ticked(name) + " is no parameter of the top level, and a column is never a "
                               "source: HSPICE takes it for a new parameter");
    }
    return v;
}

} // namespace

string LoopVariable::source_path() const {
    return (instance.empty() ? "" : instance + ".") + string(source->name());
}

const char* kind_name(LoopVariable::Kind kind) {
    using Kind = LoopVariable::Kind;
    switch (kind) {
    case Kind::Parameter: return "parameter";
    case Kind::Source: return "source";
    case Kind::Temperature: return "temperature";
    case Kind::Frequency: return "frequency";
    case Kind::Time: return "time";
    case Kind::Run: return "run";
    }
    return "?";
}

const char* kind_name(Sweep::Kind kind) {
    using Kind = Sweep::Kind;
    switch (kind) {
    case Kind::Step: return "step";
    case Kind::Lin: return "lin";
    case Kind::Dec: return "dec";
    case Kind::Oct: return "oct";
    case Kind::Points: return "poi";
    case Kind::Data: return "data";
    case Kind::Monte: return "monte";
    case Kind::Runs: return "list";
    case Kind::Optimize: return "optimize";
    }
    return "?";
}

double Loop::value(Count point, std::size_t variable) const {
    if (!rows.empty()) return rows[point * variables.size() + variable];
    if (point + 1 == points) return last;
    const auto k = static_cast<double>(point);
    return base == 0 ? first + step * k : first * std::pow(base, k / per_base);
}

void Loop::set(Count point, SweepPoint& values) const {
    using Kind = LoopVariable::Kind;
    for (std::size_t k = 0; k < variables.size(); ++k) {
        const LoopVariable& v = variables[k];
        if (v.kind == Kind::Temperature) values.temperature = value(point, k);
        // A column `temp` is a parameter too (`point_data_temp_of_param`), and `temper` is none
        // (`point_dc_temper_read`)
        const bool is_column = v.kind == Kind::Temperature && block != nullptr;
        if ((v.kind == Kind::Parameter || is_column) && !equals_ignore_case(v.name, "temper")) {
            values.parameters.push_back({v.name, value(point, k)});
        }
    }
}

AnalysisPlans analysis_plans(const Netlist& netlist, const TopLevel& top) {
    return Planner(netlist, top).run();
}

} // namespace spice
