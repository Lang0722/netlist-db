// HSPICE's arithmetic, as measured on HSPICE P-2019.06: the operators,
// truth, comparisons and built-in functions, on numbers alone.
//
// What is unusual:
// - Two values within a relative 1e-13 are equal, for all six comparisons.
//   There is no absolute margin: `1e-300==0` is false.
// - A value is true from an absolute 1e-28. `!x` is true only for 0.
// - In the condition of an `.if` line, `<` and `>` compare exactly, and any
//   value that is not 0 is true.
// - `x/0` is `x*1e28`, and `0/0` is 0.
// - The argument of `exp` stops at 80 at both ends; `sinh` and `cosh` are
//   computed from that `exp`.
// - `log`, `log10` and `db` read `|x|` from 1e-28 on, and give the negative
//   of the result for `x<0` (`db(0)` is -560).
// - `asin` and `acos` out of range give 0. `pow(0,y)` and `pwr(0,y)` give 0.
// - `min` and `max` take exactly two arguments.
#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "spice/eval.h"

namespace spice {

// The binary operators
enum class Op : std::uint8_t { Add, Sub, Mul, Div, Pow, Lt, Le, Gt, Ge, Eq, Ne, And, Or };

// What is being computed: the rules of truth and of `<` and `>` differ in
// the condition of an `.if` line.
enum class Mode : std::uint8_t {
    Value,     // an expression of a parameter, of an element line, ...
    Condition, // the condition of an `.if` or `.elseif` line, and what it reads
};

// Whether two values count as equal in a comparison
bool near(double x, double y);

// Whether `v` is true
bool truth(double v, Mode mode);

// `x op y`
double binary(Op op, double x, double y, Mode mode);

// The built-in function `name` (in lower case) of the values `args`.
// False when `name` is no built-in function. Else `out` is the value, or
// the error of a wrong number of arguments.
bool builtin(std::string_view name, const std::vector<double>& args, EvalResult& out);

// The error of a call of `name` with `found` arguments, when it takes
// `expected` of them (`2`, `2 or more`).
EvalError wrong_count(std::string_view name, const char* expected, std::size_t found);

// Whether `name` is a statistical function (`agauss`, ...). As HSPICE does
// in a nominal simulation, such a call gives its first argument.
bool is_statistical(std::string_view name);

// Whether `name` is a function of node voltages, currents and other
// results of a simulation: `v`, `i`, `lx8`, ...
bool is_simulation_function(std::string_view name);

} // namespace spice
