// The functions that an expression can call with no `.param` function of
// that name.
//
// They follow the table of built-in functions of HSPICE: `sqrt`, `log`,
// `log10` and `db` use |x| and keep the sign of x, and read |x| from
// 1e-28 on (`log(0)` is the logarithm of 1e-28); `pow(x,y)` uses the
// integer part of y; `pwr(x,y)` is |x|**y with the sign of x; both are 0
// for a base of 0; `nint` rounds to the nearest integer (`nint(2.5)` is
// 3); `db(x)` is 20*log10(x); the angles are in radians; `asin` and
// `acos` out of range give 0 with a caveat; `exp`, `sinh` and `cosh` read
// their argument up to 80 at both ends. A statistical function gives its
// nominal (first) argument, as `.op` without Monte Carlo does.
#pragma once

#include <functional>
#include <string_view>
#include <vector>

#include "query/expr/eval.h"

namespace spice::query {

// Whether `name` (in any letter case) is a built-in function. A `.param`
// function of that name hides it where it is visible.
bool is_builtin(std::string_view name);

// Whether `name` (lower case) is a statistical function: `agauss`,
// `gauss`, `aunif`, `unif`, `limit`
bool is_statistical(std::string_view name);

// The first call in `expr` of a statistical function, or null. `is_user`
// says whether a name is a visible `.param` function, which hides the
// built-in.
const Expr* statistical_call(const Expr& expr,
                             const std::function<bool(std::string_view name)>& is_user);

// The result of a call of a built-in function
enum class BuiltinCall : std::uint8_t {
    Value,
    Failed,     // a wrong number of arguments: `error` says which
    NoFunction, // `name` is no built-in function
};

// Calls the built-in function `name` (lower case) with `args`. A caveat
// on the value is added to `caveats`. The caller rejects a value that is
// not finite.
BuiltinCall call_builtin(std::string_view name, const std::vector<double>& args, double& value,
                         std::vector<Caveat>& caveats, EvalError& error);

} // namespace spice::query
