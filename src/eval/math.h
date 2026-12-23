// HSPICE's arithmetic on numbers: the operators, truth, comparisons and
// built-in functions, as measured on HSPICE P-2019.06 (golden/NOTES.md,
// "Numbers, units and operators", "Built-in and statistical functions"):
// - Values within a relative 1e-13 are equal, for all six comparisons.
// - A value is true from an absolute 1e-28; `!x` is true only for 0. In an
//   `.if` condition, `<` and `>` compare exactly and any nonzero is true.
// - `x/0` is `x*1e28`, `0/0` is 0. `exp` (and so `sinh`, `cosh`) stops its
//   argument at +-80. `log`, `log10`, `db` read `|x|` from 1e-28 on and negate
//   the result for `x<0`. `asin`, `acos` out of range give 0; `pow(0,y)` and
//   `pwr(0,y)` give 0. `min` and `max` take exactly two arguments.
// - A statistical function gives its nominal value, the first argument
//   (golden `stat_nominal`).
#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "spice/eval.h"

namespace spice {

enum class Op : std::uint8_t { Add, Sub, Mul, Div, Pow, Lt, Le, Gt, Ge, Eq, Ne, And, Or };

enum class Mode : std::uint8_t {
    Value,     // an expression of a parameter, of an element line, ...
    Condition, // the condition of an `.if` or `.elseif` line, and what it reads
};

// No absolute margin: `1e-300==0` is false.
bool near(double x, double y);

bool truth(double v, Mode mode);

double binary(Op op, double x, double y, Mode mode);

// The built-in function `name` (in lower case) of `args`, a statistical one
// too, which gives its nominal value. False when `name` is no built-in; else
// `out` is the value or an argument-count error.
bool builtin(std::string_view name, const std::vector<double>& args, EvalResult& out);

// Whether `name` (in lower case) is a built-in function, a statistical one too
bool is_builtin(std::string_view name);

// Whether `asin` or `acos` of `args` is out of its range, -1 to 1, so that it
// gives 0 (HSPICE warns: deck `eng_asin_range` of scripts/hspice_kit/engines).
bool out_of_range(std::string_view name, const std::vector<double>& args);

// The error of a call of `name` with `found` arguments, when it takes
// `expected` of them (`2`, `2 or more`).
EvalError wrong_count(std::string_view name, std::string_view expected, std::size_t found);

// The nominal value of a function whose value varies (scan/values.h): the first
// of `args`, or an argument-count error. HSPICE takes 0 to 4 arguments, and 3
// or 4 in the call of an optimization: `opt1(start,lower,upper,step)`.
EvalResult nominal_value(std::string_view name, const std::vector<double>& args);

// A function of the results of a simulation: `v`, `i`, `lx8`, ...
bool is_simulation_function(std::string_view name);

} // namespace spice
