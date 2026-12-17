// The built-in functions of expressions, after HSPICE's table. Measured rules:
// golden/NOTES.md, "Built-in and statistical functions". A statistical
// function gives its nominal (first) argument, as `.op` without Monte Carlo.
#pragma once

#include <functional>
#include <string_view>
#include <vector>

#include "query/old/expr/eval.h"

namespace spice::query::old {

// In any letter case. A visible `.param` function of the name hides it.
bool is_builtin(std::string_view name);

// `agauss`, `gauss`, `aunif`, `unif`, `limit` (`name` in lower case)
bool is_statistical(std::string_view name);

// The first statistical call in `expr`, or null. `is_user`: a visible `.param`
// function, which hides the built-in.
const Expr* statistical_call(const Expr& expr,
                             const std::function<bool(std::string_view name)>& is_user);

enum class BuiltinCall : std::uint8_t {
    Value,
    Failed,     // a wrong number of arguments: `error` says which
    NoFunction, // `name` is no built-in function
};

// `name` in lower case. The caller rejects a non-finite value.
BuiltinCall call_builtin(std::string_view name, const std::vector<double>& args, double& value,
                         std::vector<Caveat>& caveats, EvalError& error);

} // namespace spice::query::old
