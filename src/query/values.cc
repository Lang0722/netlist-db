// Values with their chains: the steps of a traced evaluation, and the
// caveats of the definitions it read.
#include "query/values.h"

#include <algorithm>

#include "command_names.h"
#include "elab/source_t0.h"
#include "query/multiplier.h"
#include "query/other_runs.h"
#include "query/paths.h"
#include "query/reasons.h"
#include "query/show.h"
#include "query/subckts.h"
#include "query/written.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

bool is_temper(const Origin& origin) {
    return origin.kind == Origin::Kind::Temp || origin.kind == Origin::Kind::Tnom ||
           origin.kind == Origin::Kind::Engine;
}

StepKind step_kind(const TraceStep& step) {
    switch (step.origin.kind) {
    case Origin::Kind::Param:
        return step.height == 0 ? StepKind::GlobalParam : StepKind::LocalParam;
    case Origin::Kind::Default: return StepKind::SubcktDefault;
    case Origin::Kind::Override: return StepKind::InstanceOverride;
    case Origin::Kind::Function: return StepKind::ParamFunction;
    case Origin::Kind::Element: return StepKind::ElementParam;
    case Origin::Kind::Card: return StepKind::ModelParam;
    case Origin::Kind::Temp:
    case Origin::Kind::Tnom:
    case Origin::Kind::Engine: break;
    }
    return StepKind::Builtin;
}

void add_once(std::vector<string>& caveats, const string& caveat) {
    if (std::find(caveats.begin(), caveats.end(), caveat) == caveats.end()) {
        caveats.push_back(caveat);
    }
}

void add_all(std::vector<string>& caveats, std::vector<string> more) {
    for (string& caveat : more) caveats.push_back(std::move(caveat));
}

// The `.temp` lines of the first run
std::vector<const Item<Command>*> temp_lines(const Level& top) {
    std::vector<const Item<Command>*> lines;
    auto add = [&](const Item<Command>& command, bool) {
        if (command_of(command.text(command->name)) == "temp") lines.push_back(&command);
    };
    for_each_written(top, &Level::commands, &BlockPlace::commands, add);
    return lines;
}

// The caveats of the choices of functions that `order` made since it had
// made `before`
std::vector<string> creation_order_caveats(const InstanceOrder& order, std::uint64_t before) {
    std::vector<string> caveats;
    const std::uint64_t made = order.decided() - before;
    const std::deque<InstanceOrder::Decision>& kept = order.last_decisions();
    const std::size_t from = made >= kept.size() ? 0 : kept.size() - made;
    for (std::size_t k = from; k < kept.size(); ++k) {
        add_once(caveats, creation_order(kept[k]));
    }
    return caveats;
}

} // namespace

struct Values::Read {
    EvalResult result;
    std::string why; // when not empty, the reason in place of that of `result`
    Trace trace;
    // The choices of functions by the order in which HSPICE creates the
    // instances (InstanceOrder::Decision)
    std::vector<string> by_creation_order;
    // The first step is the value asked for, not a definition it reads
    bool asked_first = false;
};

string written(const SourceFile& file, Span span) {
    if (!span.is_set()) return string();
    const bool quoted = span.start > 0 && (file.text[span.start - 1] == '\'' ||
                                           file.text[span.start - 1] == '"');
    return one_line(text_of(file.text, span), quoted);
}

Values::Values(const Session& session, const FoundPath& found) : session_(session), found_(found) {
    for (std::size_t k = 0; k < found.levels.size(); ++k) scopes_.push_back(scope_name(found, k));
}

Resolved Values::param(std::size_t level, string_view name, Origin* winner) const {
    const InstanceOrder& order = session_.order();
    const std::uint64_t decided = order.decided();
    Read read;
    read.result = found_.levels[level].scope->get(name, &read.trace);
    read.by_creation_order = creation_order_caveats(order, decided);
    read.asked_first = true;
    Resolved out;
    out.name = string(name);
    if (!read.trace.steps.empty()) {
        out.name = step_of(read.trace.steps.front()).name;
        if (winner != nullptr) *winner = read.trace.steps.front().origin;
    }
    answer(read, out);
    return out;
}

Resolved Values::value(std::size_t level, ValueRef value, Origin::Kind kind,
                       const ChainStep& step) const {
    const InstanceOrder& order = session_.order();
    const std::uint64_t decided = order.decided();
    Read read;
    read.result = found_.levels[level].scope->eval(value, kind, &read.trace);
    read.by_creation_order = creation_order_caveats(order, decided);
    Resolved out;
    out.name = step.name;
    out.chain.push_back(step);
    out.chain.back().has_value = read.result.ok;
    out.chain.back().value = read.result.ok ? read.result.value : 0.0;
    answer(read, out);
    return out;
}

std::vector<string> Values::multiplier_caveats(std::size_t last) const {
    std::vector<string> caveats;
    for (std::size_t k = found_.root_levels; k <= last && k < found_.steps.size(); ++k) {
        const ElementLine& line = *found_.steps[k].line;
        const KeyValue* m = m_expression(line);
        if (m == nullptr) continue;
        const EvalResult value =
            found_.levels[k - 1].scope->eval(value_ref(*line.file, m->value),
                                             Origin::Kind::Element);
        if (!value.ok || value.value > 0.0) continue;
        caveats.push_back(ticked(scopes_[k]) + " has `m=" + written(*line.file, m->value.text()) +
                          "` = " + plain_text(value.value) +
                          ": HSPICE rejects a multiplier of zero or less on an instance path "
                          "(golden `m_expr_zero`, `hier_m_zero`)");
    }
    return caveats;
}

Resolved Values::at_t0(std::size_t level, const ElementLine& line, const ChainStep& step) const {
    const ParamScope& scope = *found_.levels[level].scope;
    const InstanceOrder& order = session_.order();
    const std::uint64_t decided = order.decided();
    Read read;
    auto eval = [&](ValueRef value) {
        return scope.eval(value, Origin::Kind::Element, &read.trace);
    };
    const SourceT0 t0 = source_value_at_t0(line, eval);
    read.by_creation_order = creation_order_caveats(order, decided);
    switch (t0.status) {
    case SourceT0::Status::Value: read.result = EvalResult::of(t0.value); break;
    case SourceT0::Status::Failed: read.result = EvalResult::failed(t0.error); break;
    case SourceT0::Status::TooFewArguments: read.why = "the function has too few arguments"; break;
    case SourceT0::Status::NoPoint: read.why = "the PWL has no point"; break;
    case SourceT0::Status::Unknown:
        read.why = "the value of a " + step.name + " source at t=0 is not resolved";
        break;
    }
    Resolved out;
    out.name = "dc";
    out.chain.push_back(step);
    out.chain.back().has_value = read.result.ok;
    out.chain.back().value = read.result.ok ? read.result.value : 0.0;
    out.caveats.push_back("the line has no DC value: HSPICE's `.op` uses the value of its " +
                          step.name + " at t=0 (golden `src_fn_nodc`, `src_sin_t0`, "
                                      "`src_delay_scale`)");
    answer(read, out);
    return out;
}

Resolved Values::failed(string name, string why, const ChainStep* step) {
    Resolved out;
    out.name = std::move(name);
    out.unresolved = std::move(why);
    if (step != nullptr) {
        out.chain.push_back(*step);
        out.chain.back().has_value = false;
    }
    return out;
}

// The caveats of the evaluation itself, then those that `out` holds, then
// those of each step of the chain, each once.
void Values::answer(const Read& read, Resolved& out) const {
    std::vector<string> frame;
    std::vector<std::vector<string>> own; // of each step added to the chain
    std::vector<std::size_t> open;        // the steps open at each depth
    auto owner = [&](std::size_t depth) -> std::vector<string>& {
        return depth == 0 || depth > open.size() ? frame : own[open[depth - 1]];
    };
    for (std::size_t k = 0; k < read.trace.steps.size(); ++k) {
        const TraceStep& step = read.trace.steps[k];
        switch (step.kind) {
        case TraceStep::Kind::Read:
        case TraceStep::Kind::Call: {
            open.resize(std::min(open.size(), step.depth));
            const bool asked = read.asked_first && k == 0;
            if (is_temper(step.origin) && step.value.ok && !asked) {
                owner(step.depth).push_back(uses_temper(step.value.value,
                                                        temper_source(step.origin)));
            }
            own.push_back(definition_caveats(step));
            out.chain.push_back(step_of(step));
            open.push_back(own.size() - 1);
            break;
        }
        case TraceStep::Kind::Nominal:
            owner(step.depth).push_back(statistical_nominal(step.name));
            break;
        case TraceStep::Kind::Zero: owner(step.depth).push_back(reads_zero(step.name)); break;
        case TraceStep::Kind::OutOfRange:
            owner(step.depth).push_back(
                reset_to_zero(step.name, step.args.empty() ? 0.0 : step.args.front()));
            break;
        case TraceStep::Kind::FarRead:
            owner(step.depth).push_back(FarRead{step.name, step.levels}.message());
            break;
        }
    }
    for (const string& caveat : read.by_creation_order) frame.push_back(caveat);

    std::vector<string> caveats;
    for (const string& caveat : frame) add_once(caveats, caveat);
    for (const string& caveat : out.caveats) add_once(caveats, caveat);
    for (const std::vector<string>& of_step : own) {
        for (const string& caveat : of_step) add_once(caveats, caveat);
    }
    out.caveats = std::move(caveats);
    out.has_value = read.result.ok;
    out.value = read.result.ok ? read.result.value : 0.0;
    if (!read.why.empty()) {
        out.unresolved = read.why;
    } else if (!read.result.ok) {
        out.unresolved = why_no_value(read.result.error, session_.has_protected());
    }
}

ChainStep Values::step_of(const TraceStep& step) const {
    const Origin& origin = step.origin;
    ChainStep out;
    out.kind = step_kind(step);
    out.scope = step.height < scopes_.size() ? scopes_[step.height] : string();
    if (is_temper(origin)) {
        out.name = "temper";
    } else if (origin.file != nullptr && origin.key.is_set()) {
        out.name = string(text_of(origin.file->text, origin.key));
    } else {
        out.name = step.name;
    }
    if (origin.kind == Origin::Kind::Function) {
        out.text = function_text(step);
    } else if (origin.kind == Origin::Kind::Engine) {
        out.text = plain_text(step.value.ok ? step.value.value : 0.0) +
                   " (no `.temp` line in the first run: HSPICE's default)";
    } else if (origin.file != nullptr) {
        out.text = written(*origin.file, origin.value);
    }
    out.has_value = step.value.ok;
    out.value = step.value.ok ? step.value.value : 0.0;
    if (origin.file != nullptr && origin.key.is_set()) {
        out.has_loc = true;
        out.loc = session_.loc(origin.file, origin.key.line);
    }
    return out;
}

// `f(a,b) = body`, from the definition the step calls
string Values::function_text(const TraceStep& step) const {
    const Origin& origin = step.origin;
    const Item<ParamFunction>* function = nullptr;
    auto find = [&](const Item<ParamFunction>& f, bool) {
        if (f.file == origin.file && f->name.start == origin.key.start) function = &f;
    };
    if (step.height < found_.levels.size()) {
        for_each_written(*found_.levels[step.height].level, &Level::functions,
                         &BlockPlace::functions, find);
    }
    if (function == nullptr) return step.name + "(...)";
    string text = string((*function).text((*function)->name)) + "(";
    for (std::size_t k = 0; k < (*function)->args.size(); ++k) {
        if (k > 0) text += ",";
        text += ascii_lower((*function).text((*function)->args[k]));
    }
    return text + ") = " + written(*origin.file, origin.value);
}

// The later runs that change the definition, and the sweeps of a top-level `.param`
std::vector<string> Values::definition_caveats(const TraceStep& step) const {
    std::vector<string> caveats;
    const Origin& origin = step.origin;
    const string name = step_of(step).name;
    switch (origin.kind) {
    case Origin::Kind::Param:
    case Origin::Kind::Default:
    case Origin::Kind::Override:
        // A `.param` of a later run is at the top level: under GLOBAL it wins
        // over every definition below it
        if (step.height == 0 || session_.top().scope.parhier() == ParHier::Global) {
            add_all(caveats, param_alter_caveats(session_, name));
        }
        if (origin.kind == Origin::Kind::Param && step.height == 0) {
            add_all(caveats, swept_caveats(session_, name));
        }
        break;
    case Origin::Kind::Function: add_all(caveats, function_alter_caveats(session_, name)); break;
    case Origin::Kind::Temp:
    case Origin::Kind::Tnom:
    case Origin::Kind::Engine: {
        const std::vector<const Item<Command>*> temps = temp_lines(session_.netlist().top);
        if (!temps.empty() && (temps.size() > 1 || (*temps.front())->values.size() > 1)) {
            caveats.push_back("the deck sets more than one temperature (`.temp` at " +
                              loc_text(session_, temps.front()->file,
                                       (*temps.front())->name.line) +
                              "): HSPICE runs each one; this value uses the first");
        }
        add_all(caveats, temp_alter_caveats(session_));
        add_all(caveats, swept_caveats(session_, "temp"));
        add_all(caveats, swept_caveats(session_, "temper"));
        break;
    }
    case Origin::Kind::Element:
    case Origin::Kind::Card: break;
    }
    return caveats;
}

string Values::temper_source(const Origin& origin) const {
    const string at = origin.file == nullptr ? string()
                                             : loc_text(session_, origin.file, origin.key.line);
    switch (origin.kind) {
    case Origin::Kind::Temp: return "the first `.temp` value, at " + at;
    case Origin::Kind::Tnom:
        return "the first run has no `.temp` line, so HSPICE uses `.option tnom`, at " + at;
    default: break;
    }
    return "HSPICE's default: the first run has no `.temp` line";
}

} // namespace spice::query
