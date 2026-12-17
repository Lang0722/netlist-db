#include "eval/math.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "text/chars.h"

namespace spice {

namespace {

constexpr double kTrueFrom = 1e-28;
constexpr double kDivideByZero = 1e28; // `x/0` is `x*1e28`
constexpr double kLogFrom = 1e-28;
constexpr double kExpLimit = 80.0; // for `exp`, `sinh` and `cosh`

double flag(bool b) { return b ? 1.0 : 0.0; }

// 1 or -1 (1 for 0), NaN for NaN.
double sign_of(double x) {
    if (std::isnan(x)) return x;
    return std::signbit(x) ? -1.0 : 1.0;
}

// `x**y`: 0 for a zero base, and the integer part of `y` for a negative base.
double power(double x, double y) {
    if (x == 0.0) return 0.0;
    if (x < 0.0) return std::pow(x, std::trunc(y));
    return std::pow(x, y);
}

double limited_exp(double x) {
    if (x < -kExpLimit) x = -kExpLimit;
    if (x > kExpLimit) x = kExpLimit;
    return std::exp(x);
}

// The log of `|x|` from kLogFrom on, negated for `x < 0`.
double signed_log(double x, double (*log)(double)) {
    double y = log(std::fmax(std::fabs(x), kLogFrom));
    return x < 0.0 ? -y : y;
}

double natural_log(double x) { return std::log(x); }
double decimal_log(double x) { return std::log10(x); }

// The functions that HSPICE computes in its own way.

double f_asin(double x) { return std::fabs(x) > 1.0 ? 0.0 : std::asin(x); }
double f_acos(double x) { return std::fabs(x) > 1.0 ? 0.0 : std::acos(x); }
double f_sinh(double x) { return (limited_exp(x) - limited_exp(-x)) / 2.0; }
double f_cosh(double x) { return (limited_exp(x) + limited_exp(-x)) / 2.0; }
double f_sqrt(double x) { return sign_of(x) * std::sqrt(std::fabs(x)); }
double f_log(double x) { return signed_log(x, natural_log); }
double f_log10(double x) { return signed_log(x, decimal_log); }
double f_db(double x) { return 20.0 * signed_log(x, decimal_log); }
double f_sgn(double x) { return x > 0.0 ? 1.0 : x < 0.0 ? -1.0 : 0.0; }

// `pow` truncates the exponent.
double f_pow(double x, double y) { return x == 0.0 ? 0.0 : std::pow(x, std::trunc(y)); }
double f_pwr(double x, double y) {
    return x == 0.0 ? 0.0 : sign_of(x) * std::pow(std::fabs(x), y);
}
double f_sign(double x, double y) { return y >= 0.0 ? std::fabs(x) : -std::fabs(x); }

// The functions of the C++ library.

double f_sin(double x) { return std::sin(x); }
double f_cos(double x) { return std::cos(x); }
double f_tan(double x) { return std::tan(x); }
double f_atan(double x) { return std::atan(x); }
double f_tanh(double x) { return std::tanh(x); }
double f_asinh(double x) { return std::asinh(x); }
double f_acosh(double x) { return std::acosh(x); }
double f_atanh(double x) { return std::atanh(x); }
double f_abs(double x) { return std::fabs(x); }
double f_floor(double x) { return std::floor(x); }
double f_ceil(double x) { return std::ceil(x); }
double f_trunc(double x) { return std::trunc(x); }
double f_round(double x) { return std::round(x); }
double f_exp(double x) { return limited_exp(x); }
double f_fmod(double x, double y) { return std::fmod(x, y); }
double f_atan2(double x, double y) { return std::atan2(x, y); }
double f_hypot(double x, double y) { return std::hypot(x, y); }
double f_min(double x, double y) { return std::fmin(x, y); }
double f_max(double x, double y) { return std::fmax(x, y); }


struct Function1 {
    std::string_view name;
    double (*f)(double);
};
struct Function2 {
    std::string_view name;
    double (*f)(double, double);
};

constexpr Function1 kFunctions1[] = {
    {"sin", f_sin},     {"cos", f_cos},     {"tan", f_tan},     {"asin", f_asin},
    {"acos", f_acos},   {"atan", f_atan},   {"sinh", f_sinh},   {"cosh", f_cosh},
    {"tanh", f_tanh},   {"asinh", f_asinh}, {"acosh", f_acosh}, {"atanh", f_atanh},
    {"sqrt", f_sqrt},   {"exp", f_exp},     {"log", f_log},     {"ln", f_log},
    {"log10", f_log10}, {"abs", f_abs},     {"floor", f_floor}, {"ceil", f_ceil},
    {"int", f_trunc},   {"trunc", f_trunc}, {"nint", f_round},  {"round", f_round},
    {"sgn", f_sgn},     {"db", f_db},
};

constexpr Function2 kFunctions2[] = {
    {"pow", f_pow},     {"pwr", f_pwr},     {"sign", f_sign}, {"fmod", f_fmod},
    {"atan2", f_atan2}, {"hypot", f_hypot}, {"min", f_min},   {"max", f_max},
};

// The arguments: the nominal value, the variation, then the sigma (`agauss`,
// `gauss`), then a multiplier. The counts are those the query engine checked;
// HSPICE was not asked about others.
struct Statistical {
    std::string_view name;
    std::size_t min_args;
    std::size_t max_args;
    const char* expected;
};

constexpr Statistical kStatistical[] = {
    {"agauss", 3, 4, "3 or 4"}, {"gauss", 3, 4, "3 or 4"}, {"aunif", 2, 3, "2 or 3"},
    {"unif", 2, 3, "2 or 3"},   {"limit", 2, 2, "2"},
};

} // namespace

EvalError wrong_count(std::string_view name, std::string_view expected, std::size_t found) {
    EvalError error;
    error.kind = EvalError::Kind::Arguments;
    error.name = std::string(name);
    error.detail = std::string(expected);
    error.found = found;
    return error;
}

bool near(double x, double y) {
    return std::fabs(x - y) <= 1e-13 * std::fmax(std::fabs(x), std::fabs(y));
}

bool truth(double v, Mode mode) {
    if (mode == Mode::Condition) return v != 0.0;
    return std::fabs(v) >= kTrueFrom;
}

double binary(Op op, double x, double y, Mode mode) {
    bool exact = mode == Mode::Condition;
    switch (op) {
    case Op::Add: return x + y;
    case Op::Sub: return x - y;
    case Op::Mul: return x * y;
    case Op::Div: return y == 0.0 ? x * kDivideByZero : x / y;
    case Op::Pow: return power(x, y);
    case Op::Lt: return flag(x < y && (exact || !near(x, y)));
    case Op::Le: return flag(x < y || near(x, y));
    case Op::Gt: return flag(x > y && (exact || !near(x, y)));
    case Op::Ge: return flag(x > y || near(x, y));
    case Op::Eq: return flag(near(x, y));
    case Op::Ne: return flag(!near(x, y));
    case Op::And: return flag(truth(x, mode) && truth(y, mode));
    case Op::Or: return flag(truth(x, mode) || truth(y, mode));
    }
    return 0.0;
}

bool builtin(std::string_view name, const std::vector<double>& args, EvalResult& out) {
    for (const Function1& function : kFunctions1) {
        if (function.name != name) continue;
        out = args.size() == 1 ? EvalResult::of(function.f(args[0]))
                               : EvalResult::failed(wrong_count(name, "1", args.size()));
        return true;
    }
    for (const Function2& function : kFunctions2) {
        if (function.name != name) continue;
        out = args.size() == 2 ? EvalResult::of(function.f(args[0], args[1]))
                               : EvalResult::failed(wrong_count(name, "2", args.size()));
        return true;
    }
    for (const Statistical& function : kStatistical) {
        if (function.name != name) continue;
        bool counted = args.size() >= function.min_args && args.size() <= function.max_args;
        out = counted ? EvalResult::of(args[0])
                      : EvalResult::failed(wrong_count(name, function.expected, args.size()));
        return true;
    }
    return false;
}

bool is_builtin(std::string_view name) {
    for (const Function1& function : kFunctions1) {
        if (function.name == name) return true;
    }
    for (const Function2& function : kFunctions2) {
        if (function.name == name) return true;
    }
    return is_statistical(name);
}

bool out_of_range(std::string_view name, const std::vector<double>& args) {
    return (name == "asin" || name == "acos") && args.size() == 1 && std::fabs(args[0]) > 1.0;
}

bool is_statistical(std::string_view name) {
    for (const Statistical& function : kStatistical) {
        if (function.name == name) return true;
    }
    return false;
}

bool is_simulation_function(std::string_view name) {
    for (std::string_view known : {"v", "i", "vr", "vi", "vm", "vp", "vdb", "ir", "ii", "im", "ip",
                                   "idb", "par", "str", "lv", "lx", "deriv", "integ", "tdelay"}) {
        if (name == known) return true;
    }
    if (!starts_with(name, "lv") && !starts_with(name, "lx")) return false;
    std::string_view digits = name.substr(2);
    return std::all_of(digits.begin(), digits.end(), is_ascii_digit);
}

} // namespace spice
