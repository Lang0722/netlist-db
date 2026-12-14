#include "eval/math.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "text/chars.h"

namespace spice {

namespace {

// In an expression, a value is true from this absolute size.
constexpr double kTrueFrom = 1e-28;
// What a division by zero multiplies by
constexpr double kDivideByZero = 1e28;
// A logarithm reads a smaller size as this one.
constexpr double kLogFrom = 1e-28;
// `exp`, `sinh` and `cosh` read their argument up to this size.
constexpr double kExpLimit = 80.0;

double flag(bool b) { return b ? 1.0 : 0.0; }

// The sign of `x` as a factor: 1 or -1 (1 for 0), NaN for NaN.
double sign_of(double x) {
    if (std::isnan(x)) return x;
    return std::signbit(x) ? -1.0 : 1.0;
}

// `x**y`: 0 for a zero base and any `y`, and the integer part of `y` for a
// negative base
double power(double x, double y) {
    if (x == 0.0) return 0.0;
    if (x < 0.0) return std::pow(x, std::trunc(y));
    return std::pow(x, y);
}

// `exp`, with its argument stopped at kExpLimit at both ends
double limited_exp(double x) {
    if (x < -kExpLimit) x = -kExpLimit;
    if (x > kExpLimit) x = kExpLimit;
    return std::exp(x);
}

// A logarithm of `|x|`, from kLogFrom on, with the negative of the result
// for `x < 0`
double signed_log(double x, double (*log)(double)) {
    double y = log(std::fmax(std::fabs(x), kLogFrom));
    return x < 0.0 ? -y : y;
}

double natural_log(double x) { return std::log(x); }
double decimal_log(double x) { return std::log10(x); }

// --- the functions of one argument that HSPICE computes in its own way

double f_asin(double x) { return std::fabs(x) > 1.0 ? 0.0 : std::asin(x); }
double f_acos(double x) { return std::fabs(x) > 1.0 ? 0.0 : std::acos(x); }
double f_sinh(double x) { return (limited_exp(x) - limited_exp(-x)) / 2.0; }
double f_cosh(double x) { return (limited_exp(x) + limited_exp(-x)) / 2.0; }
// (a negative argument gives the negative of the result for `|x|`)
double f_sqrt(double x) { return sign_of(x) * std::sqrt(std::fabs(x)); }
double f_log(double x) { return signed_log(x, natural_log); }
double f_log10(double x) { return signed_log(x, decimal_log); }
double f_db(double x) { return 20.0 * signed_log(x, decimal_log); }
double f_sgn(double x) { return x > 0.0 ? 1.0 : x < 0.0 ? -1.0 : 0.0; }

// --- the same, of two arguments

// `pow`: the power with the integer part of the exponent
double f_pow(double x, double y) { return x == 0.0 ? 0.0 : std::pow(x, std::trunc(y)); }
// `pwr`: the sign of `x` times `|x|^y`
double f_pwr(double x, double y) {
    return x == 0.0 ? 0.0 : sign_of(x) * std::pow(std::fabs(x), y);
}
double f_sign(double x, double y) { return y >= 0.0 ? std::fabs(x) : -std::fabs(x); }

// --- the functions that are the ones of the C++ library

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

// --- the tables: a function is found by its name in lower case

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

} // namespace

EvalError wrong_count(std::string_view name, const char* expected, std::size_t found) {
    EvalError error;
    error.kind = EvalError::Kind::Arguments;
    error.name = std::string(name);
    error.detail = expected;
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
    return false;
}

bool is_statistical(std::string_view name) {
    for (std::string_view known : {"agauss", "gauss", "aunif", "unif", "limit"}) {
        if (name == known) return true;
    }
    return false;
}

bool is_simulation_function(std::string_view name) {
    for (std::string_view known : {"v", "i", "vr", "vi", "vm", "vp", "vdb", "ir", "ii", "im", "ip",
                                   "idb", "par", "str", "lv", "lx", "deriv", "integ", "tdelay"}) {
        if (name == known) return true;
    }
    // `lv12`, `lx8`
    if (!starts_with(name, "lv") && !starts_with(name, "lx")) return false;
    std::string_view digits = name.substr(2);
    return std::all_of(digits.begin(), digits.end(), is_ascii_digit);
}

} // namespace spice
