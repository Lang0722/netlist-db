// The parameters, branches and models of the contexts of a level.
#include "language/contexts.h"

#include <algorithm>
#include <utility>

#include "hier/instance.h"
#include "text/chars.h"

namespace spice::language {

namespace {

// The path of the levels of `run`, which share its top-level parameters
void set_run_path(Context& context, const Run& run) {
    context.path.clear();
    for (std::size_t k = 0; k < run.levels.size(); ++k) {
        const std::vector<const Level*>* branches =
            k == 0 ? &run.top.active.branches : &run.active[k - 1].branches;
        context.path.push_back(PathLevel{&run.top.scope, run.levels[k], branches, nullptr});
    }
}

} // namespace

std::unique_ptr<Run> make_run(const Netlist& netlist, std::size_t alter) {
    auto run = std::make_unique<Run>(Run{top_level(netlist), {&netlist.top}, {}});
    for (std::size_t k = 0; k < alter && k < netlist.alters.size(); ++k) {
        const Level& level = netlist.alters[k];
        define_statements(run->top.scope, level);
        activate(run->top.scope, level, run->active.emplace_back());
        run->levels.push_back(&level);
    }
    return run;
}

std::vector<const SubcktDef*> Context::defs() const {
    std::vector<const SubcktDef*> found;
    for (const Step& step : steps) found.push_back(step.def);
    return found;
}

std::unique_ptr<Context> run_context(const Run& run) {
    auto context = std::make_unique<Context>();
    set_run_path(*context, run);
    return context;
}

void enter(Context& context, const SubcktDef& def, const ElementLine* line) {
    const ParamScope& above = *context.path.back().scope;
    ActiveBranches& active = context.active.emplace_back();
    ParamScope& scope = context.scopes.emplace_back(instance_scope(above, def, line, active));
    context.path.push_back(PathLevel{&scope, &def.body, &active.branches, nullptr});
    context.steps.push_back(Step{line, &def});
    if (line != nullptr) {
        if (!context.instance.empty()) context.instance += '.';
        context.instance += ascii_lower(line->name());
    }
}

void take_branches(Context& context, const std::vector<const Level*>& branches,
                   const Netlist& netlist) {
    const std::vector<const Level*>& taken = *context.path.back().branches;
    std::vector<const Level*> missing;
    for (const Level* branch : branches) {
        if (std::find(taken.begin(), taken.end(), branch) == taken.end()) {
            missing.push_back(branch);
        }
    }
    if (missing.empty()) return;
    ParamScope* scope = nullptr;
    if (context.steps.empty()) {
        // The level is of a run, whose parameters the contexts share
        context.own_run = make_run(netlist, context.path.size() - 1);
        set_run_path(context, *context.own_run);
        scope = &context.own_run->top.scope;
    } else {
        scope = &context.scopes.back();
    }
    std::vector<const Level*>& list = context.branches.emplace_back(*context.path.back().branches);
    for (const Level* branch : missing) {
        list.push_back(branch);
        define_statements(*scope, *branch);
    }
    context.path.back().branches = &list;
}

} // namespace spice::language
