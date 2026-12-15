#include "query/expr/builtins.h"

#include "text/chars.h"

namespace spice::query {

bool is_builtin(std::string_view name) {
    return is_one_of(name,
                     {"sqrt",  "log",   "ln",    "log10", "exp",    "abs",   "db",    "int",
                      "trunc", "nint",  "round", "floor", "ceil",   "sin",   "cos",   "tan",
                      "asin",  "acos",  "atan",  "atan2", "sinh",   "cosh",  "tanh",  "asinh",
                      "acosh", "atanh", "sgn",   "pow",   "pwr",    "sign",  "fmod",  "hypot",
                      "min",   "max",   "agauss", "gauss", "aunif", "unif",  "limit"});
}

} // namespace spice::query
