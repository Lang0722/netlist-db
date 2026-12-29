#include "parameters.h"

#include "navigator.h"
#include "spice/levels.h"

namespace view {

using namespace spice;

EvalResult Parameters::value(const ElementLine& line, const Value& written) { return here().eval(value_ref(*line.file, written), Origin::Kind::Override); }
EvalResult Parameters::own(std::string_view name) { return here().get(name); }

const ParamScope& Parameters::here() {
    if (here_ != nullptr) return *here_;
    here_ = &session_.top().scope;
    const auto enter = [&](const SubcktDef& def, const ElementLine* line) { here_ = &levels_.emplace_back(instance_scope(*here_, def, line)).scope; };
    if (const SubcktDef* top = circuit_.cells[at_.start].def; top != nullptr) { // (a cell that a path starts with)
        for (const SubcktDef* around : text_parents(*top)) enter(*around, nullptr);
        enter(*top, nullptr);
    }
    for (const Call* call : at_.way) enter(*circuit_.cells[call->cell].def, call->line);
    return *here_;
}

} // namespace view
