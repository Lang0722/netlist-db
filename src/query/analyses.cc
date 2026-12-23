// The answer `analyses`, from the plans of the lines (elab/analysis_plans.h,
// elab/output_plans.h).
#include "query/analyses.h"

#include <utility>

#include "query/other_runs.h"
#include "query/show.h"
#include "query/subckts.h"
#include "text/command_names.h"

namespace spice::query {

namespace {

using std::string;

std::vector<double> values_at(const Loop& loop, Count point) {
    std::vector<double> values;
    for (std::size_t k = 0; k < loop.variables.size(); ++k) values.push_back(loop.value(point, k));
    return values;
}

// `.tran 1n 10n`, on one line
string line_text(const SourceFile& file, Span name, Span raw) {
    const string rest = one_line(text_of(file.text, raw), false);
    return "." + string(text_of(file.text, name)) + (rest.empty() ? "" : " " + rest);
}

LoopRow loop_row(const Session& session, const Loop& loop) {
    LoopRow row;
    row.kind = kind_name(loop.line->kind);
    for (const LoopVariable& v : loop.variables) {
        const bool is_source = v.kind == LoopVariable::Kind::Source;
        row.changes.push_back({kind_name(v.kind), is_source ? v.source_path() : string(v.name)});
    }
    row.points = loop.points;
    if (loop.points > 0) {
        row.first = values_at(loop, 0);
        row.last = values_at(loop, loop.points - 1);
    }
    if (!loop.rows.empty()) {
        for (Count point = 0; point < loop.points; ++point) {
            row.rows.push_back(values_at(loop, point));
        }
    }
    if (loop.block != nullptr) {
        const Item<Data>& block = *loop.block;
        row.block = string(block.text(block->name));
        row.block_loc = session.loc(block.file, block->name.line);
    }
    return row;
}

AnalysisRow analysis_row(const Session& session, const AnalysisPlan& plan) {
    const Item<Analysis>& line = *plan.line;
    AnalysisRow row;
    row.kind = command_of(line.text(line->name));
    row.text = line_text(*line.file, line->name, line->raw);
    row.loc = session.loc(line.file, line->name.line);
    row.times = plan.times;
    for (const AnalysisPlan::Interval& part : plan.intervals) {
        row.intervals.push_back({part.step, part.stop});
    }
    row.start = plan.start;
    row.uic = line->uic;
    for (const Loop& loop : plan.loops) row.loops.push_back(loop_row(session, loop));
    return row;
}

std::vector<string> texts_of(const std::vector<PlanVariable>& variables) {
    std::vector<string> texts;
    for (const PlanVariable& v : variables) texts.push_back(v.text());
    return texts;
}

OutputRow output_row(const Session& session, const OutputPlan& plan) {
    const RunLine& line = *plan.line;
    OutputRow row;
    row.command = plan.command;
    row.analysis = plan.analysis;
    row.variables = texts_of(plan.variables);
    row.loc = session.loc(line.file, line.name().line);
    return row;
}

MeasureRow measure_row(const Session& session, const MeasurePlan& plan) {
    const RunLine& line = *plan.line;
    MeasureRow row;
    row.result = string(plan.result);
    row.analysis = plan.analysis;
    row.continuous = plan.is_continuous;
    for (const MeasurePlan::Part& part : plan.parts) {
        row.parts.push_back({kind_name(part.kind), texts_of(part.variables), part.numbers});
    }
    row.text = line_text(*line.file, line.measure().name, line.measure().raw);
    row.loc = session.loc(line.file, line.name().line);
    return row;
}

// The page `page` of the rows that `row_of` makes of `plans`
template <class Row, class Plan>
bool page_of_plans(const Session& session, const std::vector<Plan>& plans,
                   Row (*row_of)(const Session&, const Plan&), const Page& page, Paged<Row>& rows,
                   QueryError& error) {
    PageRange range;
    if (!page_range(plans.size(), page, range, error)) return false;
    rows = paged<Row>(range, page);
    for (std::size_t k = range.first; k < range.last; ++k) {
        rows.items.push_back(row_of(session, plans[k]));
    }
    return true;
}

} // namespace

bool analyses(const Session& session, const Page& page, Analyses& answer, QueryError& error) {
    const AnalysisPlans& runs = session.analyses();
    const OutputPlans& read = session.outputs();
    answer = Analyses{};
    if (!page_of_plans(session, runs.plans, analysis_row, page, answer.analyses, error) ||
        !page_of_plans(session, read.outputs, output_row, page, answer.outputs, error) ||
        !page_of_plans(session, read.measures, measure_row, page, answer.measures, error)) {
        return false;
    }
    answer.temperatures = runs.temperatures;
    for (const AnalysisProblem& problem : runs.problems) answer.caveats.push_back(problem.message);
    for (const OutputProblem& problem : read.problems) answer.caveats.push_back(problem.message);
    append(answer.caveats, analysis_alter_caveats(session));
    return true;
}

} // namespace spice::query
