// One evaluation: the names and calls of a text followed level by level,
// loops, restarts, and the steps of a trace.
#include "eval/evaluation.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "eval/limits.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice {

namespace {

// An arithmetic operator as written: `*`
const char* op_text(Op op) {
    switch (op) {
    case Op::Add: return "+";
    case Op::Sub: return "-";
    case Op::Mul: return "*";
    case Op::Div: return "/";
    case Op::Pow: return "**";
    default: return "?";
    }
}

constexpr double kPi = 3.14159265358979323846;

// The first call of a statistical function in `expr` that no `.param`
// function visible at `level` hides (golden `stat_user_func`), branches not
// taken included; null when there is none.
const Expr* direct_statistical(const ScopeData& level, const Expr& expr) {
    if (expr.kind == Expr::Kind::Call && is_statistical(expr.name)) {
        const ScopeData* holder = nullptr;
        std::size_t above = 0;
        if (find_function(level, expr.name, holder, above) == nullptr) return &expr;
    }
    for (const Expr& part : expr.parts) {
        if (const Expr* call = direct_statistical(level, part)) return call;
    }
    return nullptr;
}

// The creation-order rule (spice/eval.h) for a call of `name` in a text of
// `unit` at `level`: `function` and `holder`, the nearest definition (null:
// none), become the one the call takes (null: the built-in). False when HSPICE
// rejects the call.
// - A name the top level defines: under LOCAL, the top-level one once an
//   earlier instance found none below the top level (golden
//   `func_sticky_local`, `builtin_local`).
// - A built-in name the top level does not define: the first instance decides
//   for the later ones. The built-in when it found none (golden
//   `func_shadow_scope`); when it found one, a later one that finds none is
//   rejected (golden `func_shadow_more`).
bool by_creation_order(const ScopeData& level, const std::string& name, const TextUnit& unit,
                       const Function*& function, const ScopeData*& holder) {
    if (level.parent == nullptr) return true;
    const ScopeData* top = &level;
    while (top->parent != nullptr) top = top->parent;
    CreationOrder& order = *level.session->order;
    const Functions::value_type* at_top = find_in(top->statements.functions, name);
    if (at_top != nullptr) {
        if (level.parhier == ParHier::Global || holder == top || holder == &level) return true;
    } else if (!is_builtin(name)) {
        return true;
    } else if (function == nullptr ? !order.concerns(name) : holder == &level) {
        return true;
    }
    std::vector<InstanceStep> path;
    for (const ScopeData* at = &level; at != top; at = at->parent) {
        if (at->line == nullptr) return true; // a walk that starts at a definition
        path.push_back(InstanceStep{at->line, at->def});
    }
    std::reverse(path.begin(), path.end());
    EarlierCalls earlier = order.earlier(path, unit, name);
    if (at_top != nullptr) {
        if (earlier == EarlierCalls::FirstFoundNone || earlier == EarlierCalls::LaterFoundNone) {
            function = &at_top->second;
            holder = top;
        }
        return true;
    }
    if (function != nullptr) {
        if (earlier == EarlierCalls::FirstFoundNone) function = nullptr;
        return earlier != EarlierCalls::LaterFoundNone;
    }
    return earlier != EarlierCalls::AllFound && earlier != EarlierCalls::LaterFoundNone;
}

} // namespace

EvalResult Evaluation::value_of_text(const ScopeData& level, std::string_view expr,
                                     Origin::Kind kind, Trace* trace) {
    return Evaluation(Mode::Value, trace).text(level, expr, kind);
}

// ------------------------------------------------------------ the stops

bool Evaluation::fail(EvalError error) {
    stop_.kind = Stop::Kind::Fail;
    stop_.error = std::move(error);
    return false;
}

bool Evaluation::fail(EvalError::Kind kind, std::string_view name) {
    EvalError error;
    error.kind = kind;
    error.name.assign(name);
    return fail(std::move(error));
}

bool Evaluation::stop(Stop::Kind kind, const std::string& name, std::size_t height) {
    stop_.kind = kind;
    stop_.name = name;
    stop_.height = height;
    stop_.cycle.clear();
    if (kind == Stop::Kind::Loop) stop_.cycle.push_back(name);
    stop_.closed = false;
    return false;
}

// An error that a definition holds. A Recursive error (set with
// ParamScope::set) reads as the loop that it names.
bool Evaluation::stop_on(const EvalError& error) {
    if (error.kind == EvalError::Kind::Recursive) return stop(Stop::Kind::Loop, error.name);
    return fail(error);
}

// A call too deep of a function named `key` counts as a loop of `key`.
bool Evaluation::stopped_in_loop_of(const std::string& key) const {
    return (stop_.kind == Stop::Kind::Loop || stop_.kind == Stop::Kind::CallTooDeep) &&
           stop_.name == key;
}

std::size_t Evaluation::CallHash::operator()(const Call& call) const {
    std::size_t hash = std::hash<const Function*>()(call.function);
    for (std::uint64_t bits : call.args) {
        hash = (hash ^ std::hash<std::uint64_t>()(bits)) * 0x9E3779B97F4A7C15ull;
    }
    return hash;
}

// The error of the stop: a loop names its names once it is closed. (A
// Restart is only seen in the steps of an attempt that is dropped.)
EvalError Evaluation::error_of_stop() const {
    if (stop_.kind == Stop::Kind::Fail) return stop_.error;
    EvalError error;
    error.kind = stop_.kind == Stop::Kind::CallTooDeep ? EvalError::Kind::TooDeep
                                                       : EvalError::Kind::Recursive;
    error.name = stop_.name;
    if (stop_.kind == Stop::Kind::Loop && stop_.closed) {
        for (auto name = stop_.cycle.rbegin(); name != stop_.cycle.rend(); ++name) {
            if (!error.detail.empty()) error.detail += " -> ";
            error.detail += *name;
        }
    }
    return error;
}

// ------------------------------------------------- the outermost evaluation

EvalResult Evaluation::get(const ScopeData& level, std::string_view name) {
    std::string key = ascii_lower(name);
    return outermost(level, [&](double& out) { return read(level, key, name, out); });
}

// An element value or a card item cannot call a statistical function itself.
EvalResult Evaluation::text(const ScopeData& level, std::string_view expr, Origin::Kind kind) {
    EvalError error;
    const Parsed* parsed = level.session->parse(expr, error);
    if (parsed == nullptr) return EvalResult::failed(std::move(error));
    bool direct = kind == Origin::Kind::Element || kind == Origin::Kind::Card;
    if (direct && parsed->calls_statistical) {
        if (const Expr* call = direct_statistical(level, parsed->tree)) {
            error.kind = EvalError::Kind::Statistical;
            error.name = call->name;
            return EvalResult::failed(std::move(error));
        }
    }
    TextUnit body;
    return outermost(level,
                     [&](double& out) { return eval_parsed(level, *parsed, &body, out); });
}

EvalResult Evaluation::raw_text(const ScopeData& level, std::string_view expr) {
    EvalError error;
    const Parsed* parsed = level.session->parse(expr, error);
    if (parsed == nullptr) return EvalResult::failed(std::move(error));
    TextUnit body;
    Frame frame;
    frame.text = &body;
    return outermost(level,
                     [&](double& out) { return eval_tree(level, parsed->tree, frame, out); });
}

// Runs `compute` again after each `settle` of a restart.
template <class Compute>
EvalResult Evaluation::outermost(const ScopeData& level, Compute compute) {
    for (;;) {
        Mark before = traced_ != nullptr ? mark() : Mark{};
        double value = 0;
        if (compute(value)) return EvalResult::of(value);
        if (stop_.kind != Stop::Kind::Restart) return EvalResult::failed(error_of_stop());
        if (traced_ != nullptr) roll_back(before);
        EvalError error;
        if (!settle(level, stop_.name, stop_.height, error)) {
            return EvalResult::failed(std::move(error));
        }
    }
}

// Computes `far` at the level of height `height` (`level` or above), and
// the names it leads to, each with an empty stack. False with `error` on a
// loop.
bool Evaluation::settle(const ScopeData& level, std::string far, std::size_t height,
                        EvalError& error) {
    struct Pending {
        std::string name;
        std::size_t height;
    };
    std::vector<Pending> pending;
    pending.push_back(Pending{std::move(far), height});
    while (!pending.empty()) {
        const ScopeData* holder = &level;
        while (holder->height > pending.back().height) holder = holder->parent;
        Mark before = traced_ != nullptr ? mark() : Mark{};
        double value = 0;
        if (follow(*holder, pending.back().name, value) || stop_.kind == Stop::Kind::Fail) {
            pending.pop_back(); // its level keeps the value or the error
            continue;
        }
        error = error_of_stop();
        // A level does not keep a loop, so this name would come again.
        if (stop_.kind != Stop::Kind::Restart) return false;
        if (traced_ != nullptr) roll_back(before);
        for (std::size_t k = 0; k < pending.size(); ++k) {
            // A name comes again only in a loop.
            if (pending[k].name != stop_.name || pending[k].height != stop_.height) continue;
            error.detail.clear();
            for (; k < pending.size(); ++k) error.detail += pending[k].name + " -> ";
            error.detail += stop_.name;
            return false;
        }
        pending.push_back(Pending{stop_.name, stop_.height});
    }
    return true;
}

// ------------------------------------------------------------ parameters

// `written` is the name as its reader wrote it, for the message.
bool Evaluation::read(const ScopeData& level, const std::string& key, std::string_view written,
                      double& out) {
    Binding found = find_param(level, key);
    if (found.level == nullptr) {
        if (key == "pi") {
            out = kPi;
            return true;
        }
        // Variables of a simulation: 0 in a value, an error in a condition.
        if (key == "time" || key == "hertz") {
            if (mode_ == Mode::Condition) return fail(EvalError::Kind::NotStatic, key);
            if (traced_ != nullptr) note(TraceStep::Kind::Zero, key);
            out = 0;
            return true;
        }
        return fail(EvalError::Kind::Undefined, written);
    }
    note_read(level, key, found.levels_above);
    if (!level.active.empty() && *level.active.back() == key) {
        // A text that reads its own name takes the name at the level above.
        Binding above;
        if (level.parent != nullptr) above = find_param(*level.parent, key);
        if (above.level == nullptr) {
            // An `X`-line value: HSPICE rejects it (golden `ovr_self_global`).
            if (find_in(level.passed, key) != nullptr) {
                return fail(EvalError::Kind::OverrideSelf, key);
            }
            return stop(Stop::Kind::Loop, key);
        }
        note_read(level, key, above.levels_above + 1);
        return follow(*above.level, key, out);
    }
    return follow(*found.level, key, out);
}

// The value of `key`, which `level` defines. A passed value beats the `.param`.
bool Evaluation::follow(const ScopeData& level, const std::string& key, double& out) {
    if (key == "temper" && mode_ == Mode::Condition) {
        return fail(EvalError::Kind::NotStatic, "temper");
    }
    auto& cache = traced_ == nullptr ? level.caches[mode_ == Mode::Value ? 0 : 1]
                                     : traced_->values[&level];
    auto known = cache.find(key);
    if (known != cache.end()) {
        if (!known->second.ok) return fail(known->second.error);
        out = known->second.value;
        return true;
    }
    for (const std::string* name : level.active) {
        if (*name == key) return stop(Stop::Kind::Loop, key);
    }
    if (level.active.size() >= kMaxChain || depth_ > kMaxEvalDepth) {
        return stop(Stop::Kind::Restart, key, level.height);
    }
    const Params::value_type* passed = find_in(level.passed, key);
    const Params::value_type* def = passed;
    if (def == nullptr) def = find_in(level.statements.params, key);

    std::size_t step = 0;
    if (traced_ != nullptr) step = open_step(TraceStep::Kind::Read, key, def->second, level.height);
    // A passed value is computed when the instance is made, before its body:
    // the body names that this evaluation is in are not on its way, so that
    // its value does not depend on where the evaluation started.
    std::vector<const std::string*> outer;
    if (passed != nullptr) {
        outer = level.active;
        auto is_body = [&](const std::string* name) {
            return find_in(level.passed, *name) == nullptr;
        };
        level.active.erase(std::remove_if(level.active.begin(), level.active.end(), is_body),
                           level.active.end());
    }
    level.active.push_back(&def->first);
    ++depth_;
    TextUnit text;
    if (passed != nullptr) {
        text.kind = TextUnit::Kind::Override;
    } else {
        text.kind = TextUnit::Kind::Named;
        text.name = key;
    }
    bool ok = value_of(level, def->second, &text, out);
    --depth_;
    level.active.pop_back();
    if (passed != nullptr) level.active.swap(outer);
    // A passed value whose text leads back to it is evaluated above, as a whole.
    if (!ok && passed != nullptr && level.parent != nullptr && stopped_in_loop_of(key)) {
        Stop loop = stop_;
        ok = value_of(*level.parent, passed->second, nullptr, out);
        if (!ok && stop_.kind != Stop::Kind::Restart) stop_ = std::move(loop);
    }
    if (!ok && stop_.kind == Stop::Kind::Loop && !stop_.closed) {
        stop_.cycle.push_back(key);
        stop_.closed = key == stop_.name;
    }
    if (traced_ != nullptr) close_step(step, ok, out);
    if (ok || stop_.kind == Stop::Kind::Fail) {
        cache.emplace(key, ok ? EvalResult::of(out) : EvalResult::failed(stop_.error));
        if (traced_ != nullptr) traced_->values_added.emplace_back(&level, key);
    }
    return ok;
}

bool Evaluation::value_of(const ScopeData& level, const Def& def, const TextUnit* text,
                          double& out) {
    switch (def.kind) {
    case Def::Kind::Number:
        out = def.number;
        return true;
    case Def::Kind::Expr:
        return eval_text(level, def.expr, text, out);
    case Def::Kind::Error:
        return stop_on(*def.error);
    }
    return false;
}

bool Evaluation::eval_text(const ScopeData& level, std::string_view expr, const TextUnit* text,
                           double& out) {
    EvalError error;
    const Parsed* parsed = level.session->parse(expr, error);
    if (parsed == nullptr) return fail(std::move(error));
    return eval_parsed(level, *parsed, text, out);
}

bool Evaluation::eval_parsed(const ScopeData& level, const Parsed& parsed, const TextUnit* text,
                             double& out) {
    Frame frame;
    frame.text = text;
    const Overflow outer = overflow_;
    overflow_ = Overflow();
    const bool ok = eval_tree(level, parsed.tree, frame, out);
    const Overflow overflow = overflow_;
    overflow_ = outer;
    if (!ok) return false;
    if (!std::isfinite(out)) {
        EvalError error;
        error.kind = EvalError::Kind::NotFinite;
        error.name = parsed.text;
        if (overflow.seen) {
            error.detail = short_text(overflow.x) + " " + op_text(overflow.op) + " " +
                           short_text(overflow.y);
        }
        return fail(std::move(error));
    }
    return true;
}

// ------------------------------------------------------------ expressions

bool Evaluation::eval_tree(const ScopeData& level, const Expr& expr, const Frame& frame,
                           double& out) {
    if (expr.kind == Expr::Kind::Number) {
        out = expr.number;
        return true;
    }
    if (expr.kind == Expr::Kind::Name) return eval_name(level, expr.name, frame, out);
    ++depth_;
    bool ok = eval_compound(level, expr, frame, out);
    --depth_;
    return ok;
}

// An argument of the function being evaluated, else a parameter.
bool Evaluation::eval_name(const ScopeData& level, const std::string& name, const Frame& frame,
                           double& out) {
    if (frame.function != nullptr) {
        const std::vector<std::string>& args = frame.function->args;
        for (std::size_t k = 0; k < args.size(); ++k) {
            if (args[k] == name) {
                out = frame.values[k];
                return true;
            }
        }
    }
    return read(level, name, name, out);
}

bool Evaluation::eval_compound(const ScopeData& level, const Expr& expr, const Frame& frame,
                               double& out) {
    switch (expr.kind) {
    case Expr::Kind::Negate:
        if (!eval_tree(level, expr.parts[0], frame, out)) return false;
        out = -out;
        return true;
    case Expr::Kind::Not:
        if (!eval_tree(level, expr.parts[0], frame, out)) return false;
        // `!` is exact, also in a value: only 0 is false.
        out = (out == 0.0) ? 1.0 : 0.0;
        return true;
    case Expr::Kind::Choice: {
        double condition = 0;
        if (!eval_tree(level, expr.parts[0], frame, condition)) return false;
        return eval_tree(level, expr.parts[truth(condition, mode_) ? 1 : 2], frame, out);
    }
    case Expr::Kind::Chain:
        return eval_chain(level, expr, frame, out);
    case Expr::Kind::Call:
        return call(level, expr, frame, out);
    case Expr::Kind::Number:
    case Expr::Kind::Name:
        break; // handled by `eval_tree`
    }
    return false;
}

// From left to right. `&&` and `||` read their right side only when it decides.
bool Evaluation::eval_chain(const ScopeData& level, const Expr& chain, const Frame& frame,
                            double& out) {
    double x = 0;
    if (!eval_tree(level, chain.parts[0], frame, x)) return false;
    for (std::size_t k = 0; k < chain.ops.size(); ++k) {
        Op op = chain.ops[k];
        if (op == Op::And && !truth(x, mode_)) {
            x = 0;
        } else if (op == Op::Or && truth(x, mode_)) {
            x = 1;
        } else {
            double y = 0;
            if (!eval_tree(level, chain.parts[k + 1], frame, y)) return false;
            const double result = binary(op, x, y, mode_);
            if (!overflow_.seen && !std::isfinite(result) && std::isfinite(x) &&
                std::isfinite(y)) {
                overflow_ = Overflow{true, x, op, y};
            }
            x = result;
        }
    }
    out = x;
    return true;
}

bool Evaluation::eval_args(const ScopeData& level, const Expr& call, const Frame& frame,
                           std::vector<double>& values) {
    values.resize(call.parts.size());
    for (std::size_t k = 0; k < call.parts.size(); ++k) {
        if (!eval_tree(level, call.parts[k], frame, values[k])) return false;
    }
    return true;
}

// A `.param` function hides a built-in one of its name, also a statistical
// one (golden `stat_user_func`). All the arguments of a statistical
// function are evaluated.
bool Evaluation::call(const ScopeData& level, const Expr& call, const Frame& frame,
                      double& out) {
    const std::string& name = call.name;
    if (is_simulation_function(name)) return fail(EvalError::Kind::NotStatic, name + "(...)");
    const ScopeData* holder = nullptr;
    std::size_t above = 0;
    const Function* function = find_function(level, name, holder, above);
    if (frame.text != nullptr && level.session->order != nullptr &&
        !by_creation_order(level, name, *frame.text, function, holder)) {
        return fail(EvalError::Kind::FunctionOrder, name);
    }
    if (function != nullptr) {
        above = level.height - holder->height;
        note_read(level, name, above);
        return call_user(level, call, *holder, *function, frame, out);
    }
    std::vector<double> values;
    if (!eval_args(level, call, frame, values)) return false;
    EvalResult result;
    if (!builtin(name, values, result)) return fail(EvalError::Kind::UnknownFunction, name);
    if (!result.ok) return fail(std::move(result.error));
    if (traced_ != nullptr) note_builtin(name, values);
    out = result.value;
    return true;
}

// A `.param` function of `holder`: its body reads names and calls at
// `holder`. The result is kept for this evaluation (see Call).
bool Evaluation::call_user(const ScopeData& level, const Expr& call, const ScopeData& holder,
                           const Function& function, const Frame& frame, double& out) {
    if (function.args.size() != call.parts.size()) {
        return fail(wrong_count(call.name, std::to_string(function.args.size()),
                                call.parts.size()));
    }
    // Twice the depth, so that a chain of parameters stops first, at a name
    // that `settle` can compute.
    if (frame.call_depth > kMaxCallDepth || depth_ > 2 * kMaxEvalDepth) {
        return stop(Stop::Kind::CallTooDeep, call.name);
    }
    std::vector<double> values;
    if (!eval_args(level, call, frame, values)) return false;
    Call key{&function, {}};
    for (double value : values) key.args.push_back(bits_of(value));
    auto known = calls_.find(key);
    if (known != calls_.end()) {
        if (!known->second.ok) return fail(known->second.error);
        out = known->second.value;
        return true;
    }
    if (calls_.size() >= kMaxCalls) return fail(EvalError::Kind::TooManyCalls, call.name);

    std::size_t step = 0;
    if (traced_ != nullptr) {
        step = open_step(TraceStep::Kind::Call, call.name, function.body, holder.height);
        traced_->trace->steps[step].args = values;
    }
    Frame inner{&function, values.data(), frame.call_depth + 1};
    bool ok = call_body(holder, function.body, inner, out);
    if (traced_ != nullptr) close_step(step, ok, out);
    // A loop or a call too deep depends on the calls above: not kept.
    if (ok || stop_.kind == Stop::Kind::Fail) {
        if (traced_ != nullptr) traced_->calls_added.push_back(key);
        calls_.emplace(std::move(key), ok ? EvalResult::of(out) : EvalResult::failed(stop_.error));
    }
    return ok;
}

// The body of the function of `frame`, at `holder`, which defines it.
bool Evaluation::call_body(const ScopeData& holder, const Def& body, const Frame& frame,
                           double& out) {
    switch (body.kind) {
    case Def::Kind::Number:
        out = body.number;
        return true;
    case Def::Kind::Expr: {
        EvalError error;
        const Parsed* parsed = holder.session->parse(body.expr, error);
        if (parsed == nullptr) return fail(std::move(error));
        return eval_tree(holder, parsed->tree, frame, out);
    }
    case Def::Kind::Error:
        return stop_on(*body.error);
    }
    return false;
}

// ------------------------------------------------------------ the trace


void Evaluation::note(TraceStep::Kind kind, const std::string& name) {
    TraceStep step;
    step.kind = kind;
    step.depth = traced_->depth;
    step.name = name;
    traced_->trace->steps.push_back(std::move(step));
}

void Evaluation::note_far(const std::string& name, std::size_t levels) {
    note(TraceStep::Kind::FarRead, name);
    traced_->trace->steps.back().levels = levels;
}

void Evaluation::note_builtin(const std::string& name, const std::vector<double>& args) {
    if (is_statistical(name)) {
        note(TraceStep::Kind::Nominal, name);
    } else if (out_of_range(name, args)) {
        note(TraceStep::Kind::OutOfRange, name);
        traced_->trace->steps.back().args = args;
    }
}

// The steps until `close_step(at, ...)` are inside this one.
std::size_t Evaluation::open_step(TraceStep::Kind kind, const std::string& name, const Def& def,
                                  std::size_t height) {
    note(kind, name);
    TraceStep& step = traced_->trace->steps.back();
    step.origin = def.origin;
    step.height = height;
    ++traced_->depth;
    return traced_->trace->steps.size() - 1;
}

void Evaluation::close_step(std::size_t at, bool ok, double value) {
    --traced_->depth;
    traced_->trace->steps[at].value =
        ok ? EvalResult::of(value) : EvalResult::failed(error_of_stop());
}

Evaluation::Mark Evaluation::mark() const {
    return Mark{traced_->trace->steps.size(), traced_->values_added.size(),
                traced_->calls_added.size()};
}

// Drops the steps and the values of an attempt that stopped for a restart.
void Evaluation::roll_back(const Mark& mark) {
    std::vector<TraceStep>& steps = traced_->trace->steps;
    steps.erase(steps.begin() + static_cast<std::ptrdiff_t>(mark.steps), steps.end());
    auto& values = traced_->values_added;
    for (; values.size() > mark.values; values.pop_back()) {
        traced_->values[values.back().first].erase(values.back().second);
    }
    auto& calls = traced_->calls_added;
    for (; calls.size() > mark.calls; calls.pop_back()) calls_.erase(calls.back());
}

} // namespace spice
