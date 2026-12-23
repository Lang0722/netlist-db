// One evaluation: the names and calls of a text followed level by level,
// loops, names out of reach, and the steps of a trace.
#include "eval/evaluation.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "eval/limits.h"
#include "scan/values.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice {

namespace {

constexpr double kPi = 3.14159265358979323846;

// The first call of a statistical function in `expr` that no `.param`
// function visible at `level` hides (golden `stat_user_func`), branches not
// taken included; null when there is none.
const Expr* direct_statistical(const ScopeData& level, const Expr& expr) {
    if (expr.kind == Expr::Kind::Call && is_statistical(expr.name)) {
        const ScopeData* holder = nullptr;
        if (find_function(level, expr.name, holder) == nullptr) return &expr;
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
    const Functions::value_type* at_top = top->function(name);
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
    EvalResult value = Evaluation(Mode::Value, nullptr).text(level, expr, kind);
    if (trace != nullptr) Evaluation(Mode::Value, trace).text(level, expr, kind);
    return value;
}

// ----------------------------------------------------------- the failures

bool Evaluation::fail(EvalError error) {
    error_ = std::move(error);
    return false;
}

bool Evaluation::fail(EvalError::Kind kind, std::string_view name) {
    EvalError error;
    error.kind = kind;
    error.name.assign(name);
    return fail(std::move(error));
}

bool Evaluation::fail_too_many_calls(std::string_view name, std::size_t limit) {
    fail(EvalError::Kind::TooManyCalls, name);
    error_.found = limit;
    return false;
}

bool Evaluation::fail_not_finite(const Parsed& parsed) {
    fail(EvalError::Kind::NotFinite, parsed.text);
    if (overflow_.seen) {
        error_.detail = short_text(overflow_.x);
        error_.detail.append(" ").append(op_text(overflow_.op)).append(" ");
        error_.detail += short_text(overflow_.y);
    }
    return false;
}

// The names from `open_[first]` on lead back to it. Of the values passed among
// them, the error names the first on the X line: `follow` evaluates it above.
bool Evaluation::fail_in_loop(std::size_t first) {
    auto place = [&](std::size_t k) { return open_[k].def->second.place; };
    auto name = [&](std::size_t k) { return open_[k].def->first; };
    std::size_t named = first;
    for (std::size_t k = first; k < open_.size(); ++k) {
        if (place(k) != 0 && (place(named) == 0 || place(k) < place(named))) named = k;
    }
    fail(EvalError::Kind::Recursive, name(named));
    for (std::size_t k = named; k < open_.size(); ++k) error_.detail += name(k) + " -> ";
    for (std::size_t k = first; k < named; ++k) error_.detail += name(k) + " -> ";
    error_.detail += name(named);
    return false;
}

bool Evaluation::take(const EvalResult& kept, double& out) {
    if (!kept.ok) return fail(kept.error);
    out = kept.value;
    return true;
}

std::size_t Evaluation::CallHash::operator()(const Call& call) const {
    std::size_t hash = std::hash<const Function*>()(call.function);
    for (std::uint64_t bits : call.args) {
        hash = (hash ^ std::hash<std::uint64_t>()(bits)) * 0x9E3779B97F4A7C15ull;
    }
    return hash;
}

// ------------------------------------------------- the outermost evaluation

EvalResult Evaluation::get(const ScopeData& level, std::string_view name) {
    std::string key = ascii_lower(name);
    return outermost([&](double& out) { return read(level, key, name, out); });
}

EvalResult Evaluation::get(const Binding& definition) {
    return outermost([&](double& out) { return follow(definition, out); });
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
    return outermost([&](double& out) { return eval_parsed(level, *parsed, &body, out); });
}

EvalResult Evaluation::for_simulator(const ScopeData& level, std::string_view expr,
                                     std::string& expression) {
    EvalResult value = text(level, expr, Origin::Kind::Element);
    return simulated_ ? reduced_text(level, expr, expression) : value;
}

EvalResult Evaluation::for_output(const ScopeData& level, std::string_view expr,
                                  const SimulatedNames& names, std::string& expression,
                                  std::vector<std::string>& outputs) {
    simulated_names_ = &names;
    outputs_ = &outputs;
    return reduced_text(level, expr, expression);
}

EvalResult Evaluation::reduced_text(const ScopeData& level, std::string_view expr,
                                    std::string& expression) {
    EvalError error;
    const Parsed* parsed = level.session->parse(expr, error);
    if (parsed == nullptr) return EvalResult::failed(std::move(error));
    TextUnit body;
    Frame frame;
    frame.text = &body;
    Expr reduced;
    EvalResult value = outermost([&](double& number) {
        reduced = Expr();
        reduced_calls_ = 0;
        if (outputs_ != nullptr) outputs_->clear();
        const bool ok = reduce(level, parsed->tree, frame, {}, reduced);
        number = reduced.number;
        return ok;
    });
    if (value.ok && reduced.kind != Expr::Kind::Number) expression = expr_text(reduced);
    return value;
}

EvalResult Evaluation::raw_text(const ScopeData& level, std::string_view expr) {
    EvalError error;
    const Parsed* parsed = level.session->parse(expr, error);
    if (parsed == nullptr) return EvalResult::failed(std::move(error));
    TextUnit body;
    Frame frame;
    frame.text = &body;
    return outermost([&](double& out) { return eval_tree(level, parsed->tree, frame, out); });
}

// Runs `compute` to its end. A name out of reach is computed first, with an
// empty stack; its level keeps it, and what needed it runs again.
template <class Compute>
EvalResult Evaluation::outermost(Compute compute) {
    std::vector<Binding> pending; // each one is needed by the one before it
    double value = 0;
    bool ok = false;
    for (;;) {
        far_ = Binding();
        ok = pending.empty() ? compute(value) : follow(pending.back(), value);
        if (far_.level != nullptr) {
            // A name comes again only in a loop.
            for (std::size_t k = 0; k < pending.size(); ++k) {
                if (!(pending[k] == far_)) continue;
                fail(EvalError::Kind::Recursive, far_.def->first);
                for (; k < pending.size(); ++k) error_.detail += pending[k].def->first + " -> ";
                error_.detail += far_.def->first;
                return EvalResult::failed(std::move(error_));
            }
            pending.push_back(far_);
        } else if (!pending.empty() && (ok || !failed_here())) {
            pending.pop_back(); // its level keeps the value or the error
        } else {
            break;
        }
    }
    EvalResult result = ok ? EvalResult::of(value) : EvalResult::failed(std::move(error_));
    if (traced_ != nullptr) {
        for (std::size_t k = 0; k < traced_->later.size(); ++k) {
            const Binding at = traced_->later[k];
            follow(at, value);
        }
    }
    return result;
}

// ------------------------------------------------------------- parameters

// The parameter that a text of `level` reads. In a value `hertz` is the frequency of the
// simulation, also where a parameter has this name (decks `reserved_hertz*` of
// scripts/hspice_kit/choices).
Binding Evaluation::param_of(const ScopeData& level, const std::string& key) const {
    if (mode_ == Mode::Value && key == "hertz") return Binding();
    return find_param(level, key, mode_);
}

// `written` is the name as its reader wrote it, for the message.
bool Evaluation::read(const ScopeData& level, const std::string& key, std::string_view written,
                      double& out) {
    Binding used = param_of(level, key);
    if (used.level == nullptr) {
        if (key == "pi") {
            out = kPi;
            return true;
        }
        // Variables of a simulation: 0 in a value, an error in a condition.
        if (key == "time" || key == "hertz") {
            if (mode_ == Mode::Condition) return fail(EvalError::Kind::NotStatic, key);
            simulated_ = simulated_ || open_.empty();
            if (traced_ != nullptr) note(TraceStep::Kind::Zero, key);
            out = 0;
            return true;
        }
        return fail(EvalError::Kind::Undefined, written);
    }
    if (!open_.empty() && open_.back().level == &level && open_.back().def->first == key) {
        // A text that reads its own name takes the name at the level above.
        used = level.parent != nullptr ? param_of(*level.parent, key) : Binding();
        if (used.level == nullptr) {
            // An `X`-line value: HSPICE rejects it (golden `ovr_self_global`).
            if (open_.back().def->second.place != 0) {
                return fail(EvalError::Kind::OverrideSelf, key);
            }
            return fail_in_loop(open_.size() - 1);
        }
    }
    const bool ok = follow(used, out);
    note_read(level, *used.level, key); // after the step of the name
    return ok;
}

// The value of a parameter.
bool Evaluation::follow(const Binding& at, double& out) {
    const ScopeData& level = *at.level;
    const std::string& name = at.def->first;
    const Def& def = at.def->second;
    if (name == "temper" && mode_ == Mode::Condition) {
        return fail(EvalError::Kind::NotStatic, "temper");
    }
    const bool passed = def.place != 0;
    std::size_t step = 0;
    if (def.is_number) {
        out = def.number;
        if (traced_ != nullptr && traced_->seen.emplace(at.level, at.def).second) {
            step = open_step(TraceStep::Kind::Read, name, def, level.height);
            close_step(step, true, out);
        }
        return true;
    }
    auto& cache = level.caches[mode_ == Mode::Value ? 0 : 1];
    const auto known = cache.find(name);
    const Kept* kept = known != cache.end() ? &known->second : nullptr;
    if (kept != nullptr &&
        (traced_ == nullptr || traced_->seen.count({at.level, at.def}) != 0)) {
        note_above(level, kept->above);
        return take(kept->value, out);
    }
    if (kept == nullptr) {
        // A passed value is computed before the body of its instance: the names
        // of the body that lead to it are not on its way.
        bool in_passed = false;
        for (std::size_t k = open_.size(); k-- > 0 && open_[k].level == &level;) {
            const bool is_passed = open_[k].def->second.place != 0;
            if (in_passed && !is_passed) continue;
            if (open_[k].def == at.def) return fail_in_loop(k);
            in_passed = in_passed || is_passed;
        }
    }
    if (depth_ > kMaxEvalNesting) return out_of_reach(at, kept, out);

    if (traced_ != nullptr) {
        step = open_step(TraceStep::Kind::Read, name, def, level.height);
        traced_->seen.emplace(at.level, at.def);
    }
    std::size_t above = kept != nullptr ? kept->above : 0;
    bool ok = false;
    bool loops = false; // whether the text leads back to the name
    if (!passed || above != def.place) {
        TextUnit text;
        text.kind = passed ? TextUnit::Kind::Override : TextUnit::Kind::Named;
        if (!passed) text.name = name;
        const std::size_t reader = std::exchange(above_, 0);
        open_.push_back(at);
        depth_ += kNameNesting;
        ok = value_of(level, def, &text, out);
        depth_ -= kNameNesting;
        open_.pop_back();
        above = std::exchange(above_, reader);
        loops = !ok && in_loop() && error_.name == name;
    }
    if (passed && (loops || above >= def.place)) {
        ok = value_above(at, loops, out);
        above = def.place;
    }
    if (traced_ != nullptr) close_step(step, ok, out);
    if (kept == nullptr && (ok || !failed_here())) {
        cache.emplace(name, Kept{ok ? EvalResult::of(out) : EvalResult::failed(error_), above});
    }
    note_above(level, above);
    return ok;
}

// A name past kMaxEvalNesting: `outermost` computes it. A trace takes the value
// that its level keeps, and `outermost` gives the steps.
bool Evaluation::out_of_reach(const Binding& at, const Kept* kept, double& out) {
    if (traced_ == nullptr) {
        far_ = at;
        return false;
    }
    // (no level keeps a loop)
    if (kept == nullptr) return fail(EvalError::Kind::Recursive, at.def->first);
    traced_->later.push_back(at);
    return take(kept->value, out);
}

// The text of a passed value, as a whole, at the level above. Without a value
// there, the loop of a text that leads back to its name stays the error.
bool Evaluation::value_above(const Binding& passed, bool loops, double& out) {
    EvalError loop = std::move(error_);
    const ScopeData* above = passed.level->parent;
    const bool ok = above != nullptr && value_of(*above, passed.def->second, nullptr, out);
    return ok || !loops ? ok : fail(std::move(loop));
}

// Of the text of `def`, read at `level`.
bool Evaluation::value_of(const ScopeData& level, const Def& def, const TextUnit* text,
                          double& out) {
    const Parsed* parsed = parse(level, def);
    return parsed != nullptr && eval_parsed(level, *parsed, text, out);
}

// Null when the expression of `def` is not valid. A statistical function in an
// expression, which HSPICE rejects, is noted, and has its nominal value.
const Parsed* Evaluation::parse(const ScopeData& level, const Def& def) {
    if (def.fault != Value::Fault::None) {
        fail(fault_error(def.expr, def.fault));
        return nullptr;
    }
    const bool can_vary = !def.quoted && def.origin.kind != Origin::Kind::Function;
    const Parsed* parsed = level.session->parse(def.expr, error_, can_vary);
    if (parsed == nullptr || !parsed->calls_statistical) return parsed;
    const Expr* call = direct_statistical(level, parsed->tree);
    if (call != nullptr) level.session->note_statistical(def.origin, call->name);
    return parsed;
}

bool Evaluation::eval_parsed(const ScopeData& level, const Parsed& parsed, const TextUnit* text,
                             double& out) {
    Frame frame;
    frame.start = depth_;
    frame.text = text;
    const Overflow outer = overflow_;
    overflow_ = Overflow();
    bool ok = eval_tree(level, parsed.tree, frame, out);
    if (ok && !std::isfinite(out)) ok = fail_not_finite(parsed);
    overflow_ = outer;
    return ok;
}

// ------------------------------------------------------------ expressions

bool Evaluation::eval_tree(const ScopeData& level, const Expr& expr, const Frame& frame,
                           double& out) {
    if (expr.kind == Expr::Kind::Number) {
        out = expr.number;
        return true;
    }
    if (expr.kind == Expr::Kind::Name) return eval_name(level, expr.name, frame, out);
    if (expr.kind == Expr::Kind::Output) {
        simulated_ = simulated_ || open_.empty();
        return fail(EvalError::Kind::NotStatic, expr.name);
    }
    ++depth_;
    bool ok = false;
    switch (expr.kind) {
    case Expr::Kind::Negate:
        ok = eval_tree(level, expr.parts[0], frame, out);
        out = -out;
        break;
    case Expr::Kind::Not:
        ok = eval_tree(level, expr.parts[0], frame, out);
        // `!` is exact, also in a value: only 0 is false.
        out = (out == 0.0) ? 1.0 : 0.0;
        break;
    case Expr::Kind::Choice:
        ok = eval_tree(level, expr.parts[0], frame, out) &&
             eval_tree(level, expr.parts[truth(out, mode_) ? 1 : 2], frame, out);
        break;
    case Expr::Kind::Chain:
        ok = eval_chain(level, expr, frame, out);
        break;
    case Expr::Kind::Call:
    case Expr::Kind::Varied:
        ok = call(level, expr, frame, out);
        break;
    case Expr::Kind::Number:
    case Expr::Kind::Name:
    case Expr::Kind::Output:
        break; // above
    }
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

// (the errors and the built-in functions are in functions of their own: this
// one is on the stack once for each call inside the arguments of another)
bool Evaluation::call(const ScopeData& level, const Expr& call, const Frame& frame,
                      double& out) {
    // (a `.param` function of the name is not for a value that varies: deck
    // `opt_user_function`)
    const bool varied = call.kind == Expr::Kind::Varied;
    const Function* function = nullptr;
    const ScopeData* holder = nullptr;
    if (!varied && !find_callee(level, call, frame, function, holder)) return false;
    std::vector<double> args(call.parts.size());
    for (std::size_t k = 0; k < args.size(); ++k) {
        if (!eval_tree(level, call.parts[k], frame, args[k])) return false;
    }
    if (function == nullptr) return call_builtin(call.name, args, varied, out);
    return call_user(call.name, *function, *holder, args, frame, out);
}

// The `.param` function of `holder` that `call` calls; null: a built-in one,
// which a `.param` function of its name hides, also a statistical one (golden
// `stat_user_func`).
bool Evaluation::find_callee(const ScopeData& level, const Expr& call, const Frame& frame,
                             const Function*& function, const ScopeData*& holder) {
    const std::string& name = call.name;
    function = find_function(level, name, holder);
    if (frame.text != nullptr && level.session->order != nullptr &&
        !by_creation_order(level, name, *frame.text, function, holder)) {
        return fail(EvalError::Kind::FunctionOrder, name);
    }
    if (function == nullptr) return true;
    note_read(level, *holder, name);
    if (function->args.size() != call.parts.size()) {
        return fail(
            wrong_count(name, std::to_string(function->args.size()), call.parts.size()));
    }
    if (frame.call_depth > kMaxCallDepth || depth_ - frame.start > kMaxCallNesting) {
        return fail(EvalError::Kind::TooDeep, name);
    }
    return true;
}

bool Evaluation::call_builtin(const std::string& name, const std::vector<double>& args,
                              bool varied, double& out) {
    EvalResult result;
    if (varied) {
        result = nominal_value(name, args);
    } else if (!builtin(name, args, result)) {
        return fail(EvalError::Kind::UnknownFunction, name);
    }
    if (!result.ok) return fail(std::move(result.error));
    if (traced_ != nullptr) note_builtin(name, args);
    out = result.value;
    return true;
}

// The body reads names and calls at `holder`. The result is kept for this
// evaluation (see Call).
bool Evaluation::call_user(const std::string& name, const Function& function,
                           const ScopeData& holder, const std::vector<double>& args,
                           const Frame& frame, double& out) {
    Call key{&function, {}};
    for (double value : args) key.args.push_back(bits_of(value));
    auto known = calls_.find(key);
    if (known != calls_.end()) return take(known->second, out);
    if (calls_.size() >= kMaxCalls) return fail_too_many_calls(name, kMaxCalls);

    std::size_t step = 0;
    if (traced_ != nullptr) {
        step = open_step(TraceStep::Kind::Call, name, function.body, holder.height);
        traced_->trace->steps[step].args = args;
    }
    bool ok = true;
    if (function.body.is_number) {
        out = function.body.number;
    } else {
        const Parsed* body = parse(holder, function.body);
        const Frame inner{&function, args.data(), frame.call_depth + 1, frame.start};
        ok = body != nullptr && eval_tree(holder, body->tree, inner, out);
    }
    if (traced_ != nullptr) close_step(step, ok, out);
    // (a call too deep here can have a value nearer to the start of the text)
    if (ok || !(failed_here() || error_.kind == EvalError::Kind::TooDeep)) {
        calls_.emplace(std::move(key), ok ? EvalResult::of(out) : EvalResult::failed(error_));
    }
    return ok;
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
    if (is_statistical(name) || is_optimized(name)) {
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
    traced_->trace->steps[at].value = ok ? EvalResult::of(value) : EvalResult::failed(error_);
}

} // namespace spice
