// The value of an expression. The names and the `.param` functions come
// from an environment that the caller gives.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "query/expr/parse.h"

namespace spice::query {

// A note on a value: it stands for a value that is not fixed, or it is a
// value that HSPICE gives with a warning.
struct Caveat {
    enum class Kind : std::uint8_t {
        StatisticalNominal, // the statistical function `function` gave its nominal value
        Temper,             // the value uses `temper`, the temperature of the circuit
        // `function` (`asin` or `acos`) had the argument `argument` out of
        // -1 to 1 and gave 0, as HSPICE does with a warning
        ResetToZero,
    };
    Kind kind = Kind::Temper;
    std::string function;
    double argument = 0;

    bool operator==(const Caveat& other) const {
        return kind == other.kind && function == other.function && argument == other.argument;
    }
};

// Why an expression has no value
struct EvalError {
    enum class Kind : std::uint8_t {
        Env,     // the environment had no value for a name or a call: it keeps the reason
        BadCall, // a function that is not known, or a wrong number of arguments
        Domain,  // the result is not a finite number
    };
    Kind kind = Kind::Env;
    std::string message; // BadCall, Domain
};

// What gives the values of the parameters and calls the `.param`
// functions. Names are in ASCII lower case.
class Env {
  public:
    // The value of the parameter `name`; `temper` is asked here too.
    // False when the environment has no value for it.
    virtual bool var(std::string_view name, double& value) = 0;

    enum class Called : std::uint8_t {
        Value,
        Failed,     // the environment has no value for the call
        NoFunction, // no `.param` function of the name: the built-in one is called
    };
    // Calls the `.param` function `name`. It is asked first, also for the
    // name of a built-in function: HSPICE uses a `.param` function with
    // the name of a built-in where one is visible.
    virtual Called user_fn(std::string_view name, const std::vector<double>& args,
                           double& value) = 0;

  protected:
    ~Env() = default;
};

// The value of `expr`, with its caveats (each once). False with `error`
// when it has none.
//
// `?:`, `&&` and `||` evaluate only the side that they need. A result
// that is not a finite number is an error, never a value; so is such a
// value of the environment. The first failure stops the evaluation.
bool eval(const Expr& expr, Env& env, double& value, std::vector<Caveat>& caveats,
          EvalError& error);

// Whether two values are equal in a comparison. As measured, HSPICE reads
// two values within a relative 1e-13 as equal, in all six comparisons,
// with no absolute margin: `1e-300 == 0` is false.
bool near(double x, double y);

} // namespace spice::query
