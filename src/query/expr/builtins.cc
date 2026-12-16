#include "query/expr/builtins.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// `exp`, `sinh` and `cosh` read their argument up to this size, at both
// ends, as measured (decks `eng_exp_large`, `eng_exp_huge` of
// `scripts/hspice_kit/engines`). The model selector does the same.
constexpr double kExpLimit = 80.0;

// A logarithm reads a smaller size as this one, as measured (decks
// `eng_log_zero`, `eng_db_zero`). The model selector does the same.
constexpr double kLogFrom = 1e-28;

// 1 with the sign of `x` (also of a zero)
double sign_of(double x) { return std::signbit(x) ? -1.0 : 1.0; }

double limited_exp(double x) { return std::exp(std::clamp(x, -kExpLimit, kExpLimit)); }

// A logarithm of |x|, from `kLogFrom` on, with the sign of `x`
double signed_log(double x, double (*log)(double)) {
    double y = log(std::max(std::fabs(x), kLogFrom));
    return x < 0 ? -y : y;
}

double signed_sqrt(double x) { return sign_of(x) * std::sqrt(std::fabs(x)); }
double natural_log(double x) { return signed_log(x, std::log); }
double decimal_log(double x) { return signed_log(x, std::log10); }
double decibels(double x) { return 20.0 * decimal_log(x); }
double hyperbolic_sine(double x) { return (limited_exp(x) - limited_exp(-x)) / 2.0; }
double hyperbolic_cosine(double x) { return (limited_exp(x) + limited_exp(-x)) / 2.0; }
double signum(double x) { return x == 0 ? 0.0 : sign_of(x); }

// `atanh` by this formula (that of the Rust standard library), whose last bits the
// kept answers have
double inverse_tanh(double x) { return 0.5 * std::log1p(2.0 * x / (1.0 - x)); }

// `pow(0,y)` and `pwr(0,y)` are 0 for every `y`, also 0 and -1, as for
// `**` (decks `eng_pow_zero`, `eng_pow_zero_neg`)
double integer_power(double x, double y) { return x == 0 ? 0.0 : std::pow(x, std::trunc(y)); }
double signed_power(double x, double y) {
    return x == 0 ? 0.0 : sign_of(x) * std::pow(std::fabs(x), y);
}
double with_sign_of(double x, double y) { return y < 0 ? -std::fabs(x) : std::fabs(x); }

double plain_abs(double x) { return std::fabs(x); }
double plain_trunc(double x) { return std::trunc(x); }
double plain_round(double x) { return std::round(x); }
double plain_floor(double x) { return std::floor(x); }
double plain_ceil(double x) { return std::ceil(x); }
double plain_sin(double x) { return std::sin(x); }
double plain_cos(double x) { return std::cos(x); }
double plain_tan(double x) { return std::tan(x); }
double plain_asin(double x) { return std::asin(x); }
double plain_acos(double x) { return std::acos(x); }
double plain_atan(double x) { return std::atan(x); }
double plain_tanh(double x) { return std::tanh(x); }
double plain_asinh(double x) { return std::asinh(x); }
double plain_acosh(double x) { return std::acosh(x); }
double plain_atan2(double y, double x) { return std::atan2(y, x); }
double plain_fmod(double x, double y) { return std::fmod(x, y); }
double plain_hypot(double x, double y) { return std::hypot(x, y); }
double smaller(double x, double y) { return std::fmin(x, y); }
double larger(double x, double y) { return std::fmax(x, y); }

struct Builtin {
    enum class Form : std::uint8_t {
        One,         // of one argument
        Two,         // of two arguments
        InRange,     // of one argument from -1 to 1 (`asin`, `acos`)
        Statistical, // of `min_args` to `max_args` arguments; the first is the value
    };
    string_view name;
    Form form;
    double (*one)(double);
    double (*two)(double, double);
    std::size_t min_args;
    std::size_t max_args;
};

constexpr Builtin one(string_view name, double (*f)(double)) {
    return {name, Builtin::Form::One, f, nullptr, 1, 1};
}
constexpr Builtin two(string_view name, double (*f)(double, double)) {
    return {name, Builtin::Form::Two, nullptr, f, 2, 2};
}
constexpr Builtin in_range(string_view name, double (*f)(double)) {
    return {name, Builtin::Form::InRange, f, nullptr, 1, 1};
}
// The arguments of a statistical function: the nominal value, the
// variation, then for `agauss` and `gauss` the sigma, then a multiplier
constexpr Builtin statistical(string_view name, std::size_t min_args, std::size_t max_args) {
    return {name, Builtin::Form::Statistical, nullptr, nullptr, min_args, max_args};
}

const Builtin kBuiltins[] = {
    one("sqrt", signed_sqrt),
    one("log", natural_log),
    one("ln", natural_log),
    one("log10", decimal_log),
    one("exp", limited_exp),
    one("abs", plain_abs),
    one("db", decibels),
    one("int", plain_trunc),
    one("trunc", plain_trunc),
    one("nint", plain_round),
    one("round", plain_round),
    one("floor", plain_floor),
    one("ceil", plain_ceil),
    one("sin", plain_sin),
    one("cos", plain_cos),
    one("tan", plain_tan),
    in_range("asin", plain_asin),
    in_range("acos", plain_acos),
    one("atan", plain_atan),
    two("atan2", plain_atan2),
    one("sinh", hyperbolic_sine),
    one("cosh", hyperbolic_cosine),
    one("tanh", plain_tanh),
    one("asinh", plain_asinh),
    one("acosh", plain_acosh),
    one("atanh", inverse_tanh),
    one("sgn", signum),
    two("pow", integer_power),
    two("pwr", signed_power),
    two("sign", with_sign_of),
    two("fmod", plain_fmod),
    two("hypot", plain_hypot),
    two("min", smaller),
    two("max", larger),
    statistical("agauss", 3, 4),
    statistical("gauss", 3, 4),
    statistical("aunif", 2, 3),
    statistical("unif", 2, 3),
    statistical("limit", 2, 2),
};

// The built-in function `name` (lower case); null when there is none
const Builtin* builtin_named(string_view name) {
    for (const Builtin& builtin : kBuiltins) {
        if (builtin.name == name) return &builtin;
    }
    return nullptr;
}

} // namespace

bool is_builtin(string_view name) {
    for (const Builtin& builtin : kBuiltins) {
        if (equals_ignore_case(name, builtin.name)) return true;
    }
    return false;
}

bool is_statistical(string_view name) {
    const Builtin* builtin = builtin_named(name);
    return builtin != nullptr && builtin->form == Builtin::Form::Statistical;
}

const Expr* statistical_call(const Expr& expr,
                             const std::function<bool(string_view name)>& is_user) {
    if (expr.kind == Expr::Kind::Call && is_statistical(expr.name) && !is_user(expr.name)) {
        return &expr;
    }
    for (const Expr& part : expr.parts) {
        if (const Expr* call = statistical_call(part, is_user)) return call;
    }
    return nullptr;
}

BuiltinCall call_builtin(string_view name, const std::vector<double>& args, double& value,
                         std::vector<Caveat>& caveats, EvalError& error) {
    const Builtin* builtin = builtin_named(name);
    if (builtin == nullptr) return BuiltinCall::NoFunction;
    if (args.size() < builtin->min_args || args.size() > builtin->max_args) {
        string want = std::to_string(builtin->min_args);
        if (builtin->max_args != builtin->min_args) want += " to " + std::to_string(builtin->max_args);
        error = {EvalError::Kind::BadCall, string(name) + "() takes " + want + " arguments, got " +
                                               std::to_string(args.size())};
        return BuiltinCall::Failed;
    }
    switch (builtin->form) {
    case Builtin::Form::One: value = builtin->one(args[0]); break;
    case Builtin::Form::Two: value = builtin->two(args[0], args[1]); break;
    case Builtin::Form::InRange:
        if (std::fabs(args[0]) > 1.0) {
            value = 0;
            caveats.push_back({Caveat::Kind::ResetToZero, string(name), args[0]});
        } else {
            value = builtin->one(args[0]);
        }
        break;
    case Builtin::Form::Statistical:
        value = args[0];
        caveats.push_back({Caveat::Kind::StatisticalNominal, string(name), 0});
        break;
    }
    return BuiltinCall::Value;
}

} // namespace spice::query
