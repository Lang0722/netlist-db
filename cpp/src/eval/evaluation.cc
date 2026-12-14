#include "eval/evaluation.h"

#include <cmath>
#include <cstring>
#include <utility>

#include "eval/limits.h"
#include "text/chars.h"

namespace spice {

namespace {

constexpr double kPi = 3.14159265358979323846;

// The bits of `value`: two values are the same argument of a call when
// their bits are (so `0.0` and `-0.0` are two, and a NaN equals itself).
std::uint64_t bits_of(double value) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

} // namespace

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
    return false;
}

// An error that a definition holds. A parameter set to the error Recursive
// (with ParamScope::set) reads as the loop that the error names.
bool Evaluation::stop_on(const EvalError& error) {
    if (error.kind == EvalError::Kind::Recursive) return stop(Stop::Kind::Loop, error.name);
    return fail(error);
}

// Whether the evaluation stopped on a loop of `key`. A call too deep of a
// function with the name of `key` counts as a loop of it.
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

// ------------------------------------------------- the outermost evaluation

EvalResult Evaluation::get(const ScopeData& level, std::string_view name) {
    std::string key = ascii_lower(name);
    return outermost(level, [&](double& out) { return read(level, key, name, out); });
}

EvalResult Evaluation::text(const ScopeData& level, std::string_view expr) {
    return outermost(level, [&](double& out) { return eval_text(level, expr, out); });
}

EvalResult Evaluation::raw_text(const ScopeData& level, std::string_view expr) {
    EvalError error;
    const Expr* tree = level.session->parse(expr, error);
    if (tree == nullptr) return EvalResult::failed(std::move(error));
    return outermost(level, [&](double& out) { return eval_tree(level, *tree, Frame{}, out); });
}

// The result of `compute`. A chain that is too long for the stack is
// computed from its far end (see `settle`), then `compute` runs again.
template <typename Compute>
EvalResult Evaluation::outermost(const ScopeData& level, Compute compute) {
    for (;;) {
        double value = 0;
        if (compute(value)) return EvalResult::of(value);
        EvalError error;
        switch (stop_.kind) {
        case Stop::Kind::Fail:
            return EvalResult::failed(stop_.error);
        case Stop::Kind::Loop:
        case Stop::Kind::CallTooDeep:
            error.kind = EvalError::Kind::Recursive;
            error.name = stop_.name;
            return EvalResult::failed(std::move(error));
        case Stop::Kind::Restart:
            if (!settle(level, stop_.name, stop_.height, error)) {
                return EvalResult::failed(std::move(error));
            }
            break;
        }
    }
}

// Computes the parameter `far` at the level of height `height` (`level` or
// one above it), and the ones it leads to. The first value comes with an
// empty stack, and its level keeps it. So the next evaluation of `far` gets
// further. False with `error`: a name that comes again in a chain too long
// for the stack, or a loop.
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
        double value = 0;
        if (follow(*holder, pending.back().name, value) || stop_.kind == Stop::Kind::Fail) {
            pending.pop_back(); // (its level keeps the value, or the error)
            continue;
        }
        error.kind = EvalError::Kind::Recursive;
        error.name = stop_.name;
        // (a level does not keep a loop, so this name would come again)
        if (stop_.kind != Stop::Kind::Restart) return false;
        for (const Pending& p : pending) {
            // (a name comes again only in a loop)
            if (p.name == stop_.name && p.height == stop_.height) return false;
        }
        pending.push_back(Pending{stop_.name, stop_.height});
    }
    return true;
}

// ------------------------------------------------------------ parameters

// The value of the parameter `key`, read at `level`. `written` is the name
// as its reader wrote it.
bool Evaluation::read(const ScopeData& level, const std::string& key, std::string_view written,
                      double& out) {
    Binding found = find_param(level, key);
    if (found.level == nullptr) {
        if (key == "pi") {
            out = kPi;
            return true;
        }
        // Variables of a simulation: they read 0 in a value, and a
        // condition cannot read them.
        if (key == "time" || key == "hertz") {
            if (mode_ == Mode::Condition) return fail(EvalError::Kind::NotStatic, key);
            out = 0;
            return true;
        }
        return fail(EvalError::Kind::Undefined, written);
    }
    level.session->note_read(key, found.levels_above);
    if (!level.active.empty() && *level.active.back() == key) {
        // A text that reads its own name: the name at the level above.
        Binding above;
        if (level.parent != nullptr) above = find_param(*level.parent, key);
        if (above.level == nullptr) return stop(Stop::Kind::Loop, key);
        level.session->note_read(key, above.levels_above + 1);
        return follow(*above.level, key, out);
    }
    return follow(*found.level, key, out);
}

// The value of `key`, which `level` defines.
bool Evaluation::follow(const ScopeData& level, const std::string& key, double& out) {
    if (key == "temper" && mode_ == Mode::Condition) {
        return fail(EvalError::Kind::NotStatic, "temper");
    }
    auto& cache = level.caches[mode_ == Mode::Value ? 0 : 1];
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

    level.active.push_back(&def->first);
    ++depth_;
    bool ok = value_of(level, def->second, out);
    --depth_;
    level.active.pop_back();
    // A value passed whose text leads back to it: as a whole, above.
    if (!ok && passed != nullptr && level.parent != nullptr && stopped_in_loop_of(key)) {
        ok = value_of(*level.parent, passed->second, out);
        if (!ok && stop_.kind != Stop::Kind::Restart) stop(Stop::Kind::Loop, key);
    }
    if (ok) {
        cache.emplace(key, EvalResult::of(out));
    } else if (stop_.kind == Stop::Kind::Fail) {
        cache.emplace(key, EvalResult::failed(stop_.error));
    }
    return ok;
}

// The value of a definition, evaluated at `level`.
bool Evaluation::value_of(const ScopeData& level, const Def& def, double& out) {
    switch (def.kind) {
    case Def::Kind::Number:
        out = def.number;
        return true;
    case Def::Kind::Expr:
        return eval_text(level, def.expr, out);
    case Def::Kind::Error:
        return stop_on(*def.error);
    }
    return false;
}

// The value of the expression `expr` at `level`: a finite number.
bool Evaluation::eval_text(const ScopeData& level, std::string_view expr, double& out) {
    EvalError error;
    const Expr* tree = level.session->parse(expr, error);
    if (tree == nullptr) return fail(std::move(error));
    if (!eval_tree(level, *tree, Frame{}, out)) return false;
    if (!std::isfinite(out)) return fail(EvalError::Kind::NotFinite, expr);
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
    // (an expression that holds other expressions counts in the depth)
    ++depth_;
    bool ok = eval_compound(level, expr, frame, out);
    --depth_;
    return ok;
}

// The name `name`: an argument of the function being evaluated, else a
// parameter.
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

// An expression that holds other expressions
bool Evaluation::eval_compound(const ScopeData& level, const Expr& expr, const Frame& frame,
                               double& out) {
    switch (expr.kind) {
    case Expr::Kind::Negate:
        if (!eval_tree(level, expr.parts[0], frame, out)) return false;
        out = -out;
        return true;
    case Expr::Kind::Not:
        if (!eval_tree(level, expr.parts[0], frame, out)) return false;
        // (`!` is exact, also in a value: only 0 is false)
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
        break; // (not compound: see `eval_tree`)
    }
    return false;
}

// The operands of `chain` with its operators, from left to right. `&&` and
// `||` read their right side only when it decides.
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
            x = binary(op, x, y, mode_);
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

// The call `name(args)`. A function defined with `.param` hides a built-in
// one of the same name, also a statistical one.
bool Evaluation::call(const ScopeData& level, const Expr& call, const Frame& frame,
                      double& out) {
    const std::string& name = call.name;
    if (is_simulation_function(name)) return fail(EvalError::Kind::NotStatic, name + "(...)");
    const ScopeData* holder = nullptr;
    const Function* function = find_function(level, name, holder);
    if (function != nullptr) return call_user(level, call, *holder, *function, frame, out);
    if (is_statistical(name)) {
        // the nominal value: the first argument
        if (!call.parts.empty()) return eval_tree(level, call.parts[0], frame, out);
        EvalError error;
        error.kind = EvalError::Kind::Arguments;
        error.name = name;
        error.detail = "2 or more";
        return fail(std::move(error));
    }
    std::vector<double> values;
    if (!eval_args(level, call, frame, values)) return false;
    EvalResult result;
    if (!builtin(name, values, result)) return fail(EvalError::Kind::UnknownFunction, name);
    if (!result.ok) return fail(std::move(result.error));
    out = result.value;
    return true;
}

// The call of `function`, which the level `holder` defines with `.param`.
// The names and the calls of its body are read at `holder`. The result is
// kept until the end of this evaluation: the values of the parameters do
// not change meanwhile, so the same call gives the same result.
bool Evaluation::call_user(const ScopeData& level, const Expr& call, const ScopeData& holder,
                           const Function& function, const Frame& frame, double& out) {
    if (function.args.size() != call.parts.size()) {
        EvalError error;
        error.kind = EvalError::Kind::Arguments;
        error.name = call.name;
        error.detail = "as many";
        error.found = call.parts.size();
        return fail(std::move(error));
    }
    // (twice the depth: a chain of parameters stops first, at a name that
    // can be settled)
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

    Frame inner{&function, values.data(), frame.call_depth + 1};
    bool ok = call_body(holder, function.body, inner, out);
    // (a loop and the depth depend on the calls above this one: not kept)
    if (ok) {
        calls_.emplace(std::move(key), EvalResult::of(out));
    } else if (stop_.kind == Stop::Kind::Fail) {
        calls_.emplace(std::move(key), EvalResult::failed(stop_.error));
    }
    return ok;
}

// The value of `body`, the body of the function of `frame`, at the level
// `holder` that defines the function.
bool Evaluation::call_body(const ScopeData& holder, const Def& body, const Frame& frame,
                           double& out) {
    switch (body.kind) {
    case Def::Kind::Number:
        out = body.number;
        return true;
    case Def::Kind::Expr: {
        EvalError error;
        const Expr* tree = holder.session->parse(body.expr, error);
        if (tree == nullptr) return fail(std::move(error));
        return eval_tree(holder, *tree, frame, out);
    }
    case Def::Kind::Error:
        return stop_on(*body.error);
    }
    return false;
}

} // namespace spice
