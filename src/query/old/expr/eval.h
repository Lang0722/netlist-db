// The value of an expression; names and `.param` functions come from the
// caller's environment.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "query/old/expr/parse.h"

namespace spice::query::old {

// A value that is not fixed, or that HSPICE gives with a warning
struct Caveat {
    enum class Kind : std::uint8_t {
        StatisticalNominal, // the statistical function `function` gave its nominal value
        Temper,             // the value uses `temper`
        ResetToZero,        // `asin`/`acos` of `argument` out of [-1, 1] gave 0
    };
    Kind kind = Kind::Temper;
    std::string function;
    double argument = 0;

    bool operator==(const Caveat& other) const {
        return kind == other.kind && function == other.function && argument == other.argument;
    }
};

struct EvalError {
    enum class Kind : std::uint8_t {
        Env,     // the environment had no value; it keeps the reason
        BadCall, // a function that is not known, or a wrong number of arguments
        Domain,  // the result is not a finite number
    };
    Kind kind = Kind::Env;
    std::string message; // BadCall, Domain
};

// Gives parameter values and calls `.param` functions. Names are lower case.
class Env {
  public:
    // `temper` is asked here too.
    virtual bool var(std::string_view name, double& value) = 0;

    enum class Called : std::uint8_t {
        Value,
        Failed,     // the environment has no value for the call
        NoFunction, // no `.param` function of the name: the built-in one is called
    };
    // Asked first, also for a built-in name: a visible `.param` function hides
    // the built-in.
    virtual Called user_fn(std::string_view name, const std::vector<double>& args,
                           double& value) = 0;

  protected:
    ~Env() = default;
};

// With its caveats, each once. `?:`, `&&` and `||` evaluate only the side they
// need. A non-finite result (or environment value) is an error; the first
// failure stops the evaluation.
bool eval(const Expr& expr, Env& env, double& value, std::vector<Caveat>& caveats,
          EvalError& error);

// Equal within a relative 1e-13, no absolute margin, in all six comparisons
// (deck `eng_lt_tol`).
bool near(double x, double y);

} // namespace spice::query::old
