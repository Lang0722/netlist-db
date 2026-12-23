// The answer `analyses`, from the plans of the lines (elab/analysis_plans.h).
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
    row.text = "." + string(line.text(line->name));
    const string rest = one_line(line.text(line->raw), false);
    if (!rest.empty()) row.text += " " + rest;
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

} // namespace

bool analyses(const Session& session, const Page& page, Analyses& answer, QueryError& error) {
    const AnalysisPlans& all = session.analyses();
    PageRange range;
    if (!page_range(all.plans.size(), page, range, error)) return false;
    answer = Analyses{};
    answer.temperatures = all.temperatures;
    answer.analyses = paged<AnalysisRow>(range, page);
    for (std::size_t k = range.first; k < range.last; ++k) {
        answer.analyses.items.push_back(analysis_row(session, all.plans[k]));
    }
    for (const AnalysisProblem& problem : all.problems) answer.caveats.push_back(problem.message);
    append(answer.caveats, analysis_alter_caveats(session));
    return true;
}

} // namespace spice::query
