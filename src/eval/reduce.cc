// The expression that a simulator takes for a value of an element line: the
// text of the line with what the netlist gives as numbers. What is left are the
// results of the simulation, `time` and `hertz`, and what is computed from them.
#include <cmath>
#include <utility>

#include "eval/evaluation.h"
#include "eval/limits.h"
#include "scan/values.h"

namespace spice {

namespace {

bool is_number(const Expr& expr) { return expr.kind == Expr::Kind::Number; }

std::size_t parts_of(const Expr& expr) {
    std::size_t count = 1;
    for (const Expr& part : expr.parts) count += parts_of(part);
    return count;
}

void set_number(double number, Expr& out) {
    out = Expr();
    out.number = number;
}

} // namespace

// (each kind has a function of its own, so that this one takes little stack)
bool Evaluation::reduce(const ScopeData& level, const Expr& expr, const Frame& frame,
                        const std::vector<Expr>& args, Expr& out) {
    switch (expr.kind) {
    case Expr::Kind::Number:
        out = expr;
        return true;
    case Expr::Kind::Output:
        // Its nodes are those of the level of the line, where its text is.
        if (frame.function != nullptr) return fail(EvalError::Kind::NotStatic, expr.name);
        if (outputs_ != nullptr) outputs_->push_back(expr.name);
        out = expr;
        return true;
    case Expr::Kind::Name:
        return reduce_name(level, expr, frame, args, out);
    default:
        break;
    }
    ++depth_;
    const bool ok = expr.kind == Expr::Kind::Call ? reduce_call(level, expr, frame, args, out)
                                                  : reduce_parts(level, expr, frame, args, out);
    --depth_;
    return ok;
}

bool Evaluation::reduce_name(const ScopeData& level, const Expr& expr, const Frame& frame,
                             const std::vector<Expr>& args, Expr& out) {
    for (std::size_t k = 0; k < args.size(); ++k) {
        if (frame.function->args[k] == expr.name) {
            written_steps_ += parts_of(args[k]);
            if (written_steps_ > kMaxWrittenSteps) {
                return fail_too_many_calls(expr.name, kMaxWrittenSteps);
            }
            out = args[k];
            return true;
        }
    }
    const bool is_variable =
        expr.name == "time" || expr.name == "hertz" ||
        (simulated_names_ != nullptr && simulated_names_->is_result(expr.name));
    if (is_variable && param_of(level, expr.name).level == nullptr) {
        out = expr;
        return true;
    }
    double number = 0;
    if (!read(level, expr.name, expr.name, number)) return false;
    set_number(number, out);
    return true;
}

// What an evaluation would not read is not read here: the value that a `?:`
// does not choose, and what follows an operand that decides a `&&` or `||`.
bool Evaluation::reduce_parts(const ScopeData& level, const Expr& expr, const Frame& frame,
                              const std::vector<Expr>& args, Expr& out) {
    out.kind = expr.kind;
    out.ops = expr.ops;
    bool all_numbers = true;
    for (std::size_t k = 0; k < expr.parts.size(); ++k) {
        Expr& part = out.parts.emplace_back();
        if (!reduce(level, expr.parts[k], frame, args, part)) return false;
        all_numbers = all_numbers && is_number(part);
        if (!all_numbers) continue;
        const bool holds = truth(part.number, mode_);
        if (expr.kind == Expr::Kind::Choice && k == 0) {
            out = Expr();
            return reduce(level, expr.parts[holds ? 1 : 2], frame, args, out);
        }
        if (k < expr.ops.size() && ((expr.ops[k] == Op::And && !holds) ||
                                    (expr.ops[k] == Op::Or && holds))) {
            set_number(holds ? 1 : 0, out);
            return true;
        }
    }
    return !all_numbers || to_number(level, frame, out);
}

bool Evaluation::reduce_call(const ScopeData& level, const Expr& call, const Frame& frame,
                             const std::vector<Expr>& args, Expr& out) {
    const Function* function = nullptr;
    const ScopeData* holder = nullptr;
    if (!find_callee(level, call, frame, function, holder)) return false;
    // `gmo(m1)` (deck `out_par_names`). Else it is an undefined function, whatever its
    // arguments are (`out_par_no_element`).
    if (simulated_names_ != nullptr && function == nullptr && !is_builtin(call.name)) {
        if (call.parts.size() != 1 || call.parts[0].kind != Expr::Kind::Name ||
            !simulated_names_->is_output(call.name, call.parts[0].name)) {
            return fail(EvalError::Kind::UnknownFunction, call.name);
        }
        outputs_->push_back(expr_text(call));
        out = call;
        return true;
    }
    std::vector<Expr> values(call.parts.size());
    bool all_numbers = true;
    for (std::size_t k = 0; k < values.size(); ++k) {
        if (!reduce(level, call.parts[k], frame, args, values[k])) return false;
        all_numbers = all_numbers && is_number(values[k]);
    }
    if (function != nullptr) {
        if (++written_steps_ > kMaxWrittenSteps) {
            return fail_too_many_calls(call.name, kMaxWrittenSteps);
        }
        if (function->body.is_number) {
            set_number(function->body.number, out);
            return true;
        }
        const Parsed* body = parse(*holder, function->body);
        const Frame inner{function, nullptr, frame.call_depth + 1, frame.start};
        return body != nullptr && reduce(*holder, body->tree, inner, values, out);
    }
    // (with any numbers, for the errors of a call)
    double number = 0;
    if (!call_builtin(call.name, std::vector<double>(values.size()), false, number)) return false;
    if (is_statistical(call.name)) { // its nominal value
        if (!values.empty()) out = std::move(values[0]);
        return true;
    }
    out.kind = Expr::Kind::Call;
    out.name = call.name;
    out.parts = std::move(values);
    return !all_numbers || to_number(level, frame, out);
}

// `expr`, whose operands are numbers, becomes its number.
bool Evaluation::to_number(const ScopeData& level, const Frame& frame, Expr& expr) {
    double number = 0;
    if (!eval_tree(level, expr, frame, number)) return false;
    if (!std::isfinite(number)) return fail(EvalError::Kind::NotFinite, expr_text(expr));
    set_number(number, expr);
    return true;
}

} // namespace spice
