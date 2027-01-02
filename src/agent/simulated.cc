#include "agent/simulated.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

#include "agent/rows.h"
#include "query/analyses.h"
#include "query/resolve_param.h"
#include "scan/number.h"

namespace spice::agent {

using std::size_t;
using std::string;
using std::string_view;

namespace {

constexpr size_t kMostLines = 60; // of the analyses and the measures
constexpr size_t kMostOutputs = 12;
constexpr size_t kMostVariables = 20; // of an output line
constexpr size_t kMostNumbers = 30;   // of a block of data
constexpr size_t kMostNotes = 20;

bool is_number(string_view text, double& value) {
    ScannedNumber number;
    if (!scan_number(text, number) || number.len != text.size()) return false;
    value = number.value;
    return true;
}

// The numbers that a line of the netlist shows itself: the others are formulas
class Written {
  public:
    explicit Written(string_view line) {
        while (!line.empty()) {
            const size_t end = std::min(line.find_first_of(" =(),"), line.size());
            double number = 0;
            if (is_number(line.substr(0, end), number)) numbers_.push_back(number);
            line.remove_prefix(std::min(end + 1, line.size()));
        }
    }
    bool has(double x) const {
        return std::any_of(numbers_.begin(), numbers_.end(),
                           [&](double one) { return std::fabs(one - x) <= 1e-9 * std::fabs(x); });
    }

  private:
    std::vector<double> numbers_;
};

string name_of(const query::LoopTarget& target) {
    return target.name.empty() ? target.kind : target.name;
}

// `corner: vdd temp = 0.8 -40; 0.9 25`
string data_text(const query::LoopRow& loop) {
    Texts names, rows;
    for (const query::LoopTarget& target : loop.changes) names.push_back(name_of(target));
    for (const std::vector<double>& row : loop.rows) {
        Texts numbers;
        for (double x : row) numbers.push_back(si(x));
        rows.push_back(joined(numbers, " "));
    }
    return joined(names, " ") + " = " + joined(rows, "; ");
}

// `vdd from 800m to 1 in 3 points`; empty when the line says it itself
string loop_text(const query::LoopRow& loop, const Written& line) {
    if (loop.kind == "data" && !loop.rows.empty() &&
        loop.rows.size() * loop.changes.size() <= kMostNumbers) {
        return data_text(loop);
    }
    const string points = loop.points == 0 ? "" : count(loop.points, "point");
    const bool are_known =
        loop.first.size() >= loop.changes.size() && loop.last.size() >= loop.changes.size();
    if (!are_known) return points;
    Texts changes;
    bool is_written = true;
    for (size_t k = 0; k < loop.changes.size(); ++k) {
        const double first = loop.first[k], last = loop.last[k];
        if (loop.changes[k].kind == "run") { // (Monte Carlo: its number is on the line)
            if (!line.has(last)) changes.push_back(count(loop.points, "run"));
            continue;
        }
        is_written = is_written && line.has(first) && line.has(last);
        changes.push_back(name_of(loop.changes[k]) + " from " + si(first) + " to " + si(last));
    }
    if (is_written) {
        return loop.changes.size() == 1 && loop.changes[0].kind == "run" ? joined(changes) : "";
    }
    return joined(changes) + (points.empty() ? "" : " in " + points);
}

// What an analysis runs, where its line has formulas or names rows of data
string plan_text(const query::AnalysisRow& row) {
    const Written line(row.text);
    Texts all;
    for (const query::AnalysisRow::Interval& part : row.intervals) {
        if (!line.has(part.step) || !line.has(part.stop)) {
            all.push_back("steps of " + si(part.step) + "s up to " + si(part.stop) + "s");
        }
    }
    if (row.start != 0 && !line.has(row.start)) {
        all.push_back("results from " + si(row.start) + "s on");
    }
    for (double time : row.times) {
        if (!line.has(time)) all.push_back("at " + si(time) + "s");
    }
    for (const query::LoopRow& loop : row.loops) {
        if (string text = loop_text(loop, line); !text.empty()) all.push_back(std::move(text));
    }
    return joined(all);
}

// `trig val=450m`: the numbers of a measure that are formulas on its line
string numbers_text(const query::MeasureRow& row) {
    const Written line(row.text);
    Texts all;
    for (const query::MeasureRow::Part& part : row.parts) {
        for (const MeasureNumber& one : part.values) {
            // (only the simulation knows it, or it stands for a word: `fall=last` is -1)
            if (!one.expression.empty() || one.value < 0 || line.has(one.value)) continue;
            all.push_back(part.kind + " " + one.name + "=" + si(one.value));
        }
    }
    return joined(all);
}

// The lines that run, measure and write something
Texts commands(const Bench& bench, const query::Analyses& all) {
    const auto line_of = [&](const string& text, const query::Loc& loc, const string& more) {
        return text + " (" + bench.place(loc.file, loc.line) + ")" +
               (more.empty() ? "" : ": " + more);
    };
    Texts lines;
    for (const query::AnalysisRow& row : all.analyses.items) {
        lines.push_back(line_of(row.text, row.loc, plan_text(row)));
    }
    for (const query::MeasureRow& row : all.measures.items) {
        lines.push_back(line_of(row.text, row.loc, numbers_text(row)));
    }
    // (there can be more than the answer has)
    const size_t total = all.analyses.total + all.measures.total;
    lines.resize(std::min(lines.size(), kMostLines));
    if (total > lines.size()) lines.push_back("… and " + whole(total - lines.size()) + " more");
    for (size_t k = 0; k < all.outputs.items.size() && k < kMostOutputs; ++k) {
        const query::OutputRow& row = all.outputs.items[k];
        lines.push_back(line_of("." + row.command + " " + row.analysis + " " +
                                    first_of(row.variables, kMostVariables, " "),
                                row.loc, ""));
    }
    if (all.outputs.total > kMostOutputs) {
        lines.push_back("… and " + whole(all.outputs.total - kMostOutputs) +
                        " more lines that write results");
    }
    return lines;
}

// `post=1`, `probe`
string options_text(const Value& list) {
    Texts all;
    for (const Value& one : list.elements()) {
        all.push_back(text_of(one["name"]) + (one.has("text") ? "=" + text_of(one["text"]) : ""));
    }
    return first_of(all, 60);
}

// `wn=1u`, and a formula with its value: `wp='2*wn'=2u`
string parameters_text(const query::Session& session, const Value& list) {
    constexpr size_t kMost = 80;
    Texts all;
    for (const Value& one : list.elements()) {
        const string name = text_of(one["name"]), text = text_of(one["text"]);
        double number = 0;
        query::Resolved found;
        query::QueryError error;
        const bool is_formula = all.size() < kMost && !is_number(text, number) &&
                                query::resolve_param(session, "", name, found, error) &&
                                found.has_value;
        all.push_back(name + "=" + (is_formula ? "'" + text + "'=" + si(found.value) : text));
    }
    return first_of(all, kMost);
}

} // namespace

Texts simulated(Bench& bench) {
    const query::Session& session = bench.netlist().session();
    Value simulation;
    string fault;
    query::Analyses all;
    query::Page page;
    page.limit = kMostLines;
    query::QueryError error;
    if (!read_answer(bench.navigator().simulation(), simulation, fault)) return {sentence(fault)};
    if (!query::analyses(session, page, all, error)) return {sentence(error.message)};
    Lines lines;
    const Texts runs = commands(bench, all);
    lines.add(runs.empty() ? "The netlist has no analysis."
                           : "What is simulated:\n" + joined(runs, "\n"));
    all.caveats.resize(std::min(all.caveats.size(), kMostNotes));
    lines.add(notes_of(all.caveats));
    Texts temperatures, libraries;
    for (double t : all.temperatures) temperatures.push_back(plain(t, 6));
    if (!temperatures.empty()) lines.add("Temperature: " + joined(temperatures) + " °C");
    for (const Value& one : simulation["libraries"].elements()) {
        libraries.push_back(text_of(one["section"]) + " of " + text_of(one["library"]) + " (" +
                            bench.place_of(one) + ")");
    }
    if (!libraries.empty()) {
        lines.add("Sections of libraries (the corner): " + first_of(libraries, 30));
    }
    if (const string options = options_text(simulation["options"]); !options.empty()) {
        lines.add("Options: " + options);
    }
    if (const string params = parameters_text(session, simulation["params"]); !params.empty()) {
        lines.add("Parameters: " + params);
    }
    if (const size_t others = session.netlist().alters.size(); others > 0) {
        lines.add(count(others, ".alter block") + (others == 1 ? " changes" : " change") +
                  " the netlist for more runs: the answers are about the first run.");
    }
    return lines.lines();
}

} // namespace spice::agent
