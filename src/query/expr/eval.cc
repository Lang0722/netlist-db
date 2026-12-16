#include "query/expr/eval.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "query/expr/builtins.h"
#include "text/number_text.h"

namespace spice::query {

namespace {

using std::string;

// What a division by zero multiplies by: `x/0` is `x*1e28`, and `0/0` is
// 0, as measured (decks `eng_div_zero`, `eng_zero_div_zero` of
// `scripts/hspice_kit/engines`). The model selector does the same.
constexpr double kDivideByZero = 1e28;

// A value is true in `?:`, `&&` and `||` from this size on, as measured
// (deck `eng_tiny_true`). `!x` is true only for 0.
constexpr double kTrueFrom = 1e-28;

bool is_true(double v) { return std::fabs(v) >= kTrueFrom; }

double truth(bool b) { return b ? 1.0 : 0.0; }

// `x**y` as the table of HSPICE has it: for x < 0 the integer part of y
// is used, and `0**y` is 0 for every y, also `0**0` and `0**-1`.
double power(double x, double y) {
    if (x < 0) return std::pow(x, std::trunc(y));
    if (x == 0) return 0.0;
    return std::pow(x, y);
}

class Evaluation {
  public:
    Evaluation(Env& env, std::vector<Caveat>& caveats, EvalError& error)
        : env_(env), caveats_(caveats), error_(error) {}

    bool value_of(const Expr& e, double& v) {
        switch (e.kind) {
        case Expr::Kind::Num:
            v = e.num;
            return finite(v) || domain("number is out of range");
        case Expr::Kind::Ident:
            if (!env_.var(e.name, v)) return env_failed();
            if (e.name == "temper") add({Caveat::Kind::Temper, "", 0});
            return finite(v) || domain("'" + e.name + "' is not a finite number");
        case Expr::Kind::Call: return call(e, v);
        case Expr::Kind::Unary:
            if (!value_of(e.parts[0], v)) return false;
            if (e.unary == UnOp::Neg) v = -v;
            if (e.unary == UnOp::Not) v = truth(v == 0);
            return true;
        case Expr::Kind::Binary: return binary(e, v);
        case Expr::Kind::Ternary: {
            double condition = 0;
            if (!value_of(e.parts[0], condition)) return false;
            return value_of(e.parts[is_true(condition) ? 1 : 2], v);
        }
        }
        return false;
    }

  private:
    static bool finite(double v) { return std::isfinite(v); }

    bool domain(string message) {
        error_ = {EvalError::Kind::Domain, std::move(message)};
        return false;
    }

    bool env_failed() {
        error_ = {EvalError::Kind::Env, ""};
        return false;
    }

    // Adds `caveat` unless it is there
    void add(Caveat caveat) {
        if (std::find(caveats_.begin(), caveats_.end(), caveat) == caveats_.end()) {
            caveats_.push_back(std::move(caveat));
        }
    }

    bool call(const Expr& e, double& v) {
        std::vector<double> args(e.parts.size());
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (!value_of(e.parts[i], args[i])) return false;
        }
        switch (env_.user_fn(e.name, args, v)) {
        case Env::Called::Value: break;
        case Env::Called::Failed: return env_failed();
        case Env::Called::NoFunction: {
            std::vector<Caveat> noted;
            switch (call_builtin(e.name, args, v, noted, error_)) {
            case BuiltinCall::Value: break;
            case BuiltinCall::Failed: return false;
            case BuiltinCall::NoFunction:
                error_ = {EvalError::Kind::BadCall, "unknown function '" + e.name + "'"};
                return false;
            }
            for (Caveat& caveat : noted) add(std::move(caveat));
            break;
        }
        }
        return finite(v) || domain(e.name + "() is not a finite number");
    }

    bool binary(const Expr& e, double& v) {
        double a = 0;
        double b = 0;
        if (!value_of(e.parts[0], a)) return false;
        // `&&` and `||` read their right side only when they need it
        if (e.binary == BinOp::And || e.binary == BinOp::Or) {
            if (is_true(a) == (e.binary == BinOp::Or)) {
                v = truth(e.binary == BinOp::Or);
                return true;
            }
            if (!value_of(e.parts[1], b)) return false;
            v = truth(is_true(b));
            return true;
        }
        if (!value_of(e.parts[1], b)) return false;
        switch (e.binary) {
        case BinOp::Pow: v = power(a, b); break;
        case BinOp::Mul: v = a * b; break;
        case BinOp::Div: v = b == 0 ? a * kDivideByZero : a / b; break;
        case BinOp::Add: v = a + b; break;
        case BinOp::Sub: v = a - b; break;
        case BinOp::Lt: v = truth(a < b && !near(a, b)); break;
        case BinOp::Le: v = truth(a < b || near(a, b)); break;
        case BinOp::Gt: v = truth(a > b && !near(a, b)); break;
        case BinOp::Ge: v = truth(a > b || near(a, b)); break;
        case BinOp::Eq: v = truth(near(a, b)); break;
        case BinOp::Ne: v = truth(!near(a, b)); break;
        case BinOp::And:
        case BinOp::Or: break;
        }
        return finite(v) || domain(plain_text(a) + " " + string(op_text(e.binary)) + " " +
                                   plain_text(b) + " is not a finite number");
    }

    Env& env_;
    std::vector<Caveat>& caveats_;
    EvalError& error_;
};

} // namespace

bool eval(const Expr& expr, Env& env, double& value, std::vector<Caveat>& caveats,
          EvalError& error) {
    caveats.clear();
    return Evaluation(env, caveats, error).value_of(expr, value);
}

bool near(double x, double y) {
    return std::fabs(x - y) <= 1e-13 * std::max(std::fabs(x), std::fabs(y));
}

} // namespace spice::query
