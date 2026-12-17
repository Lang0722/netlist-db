// Why a value has none, and the caveats on a value: the wording of the
// answers about parameters and elements. The rules are the engine's
// (spice/eval.h); these texts name the golden cases that measured them.
#pragma once

#include <string>
#include <string_view>

#include "hier/order.h"
#include "spice/eval.h"

namespace spice::query {

// `x` with 7 significant digits, without zeros at the end: `2`, `1500`,
// `0.0015`, `1.4e-12` (an exponent past -3..6)
std::string short_number(double x);

// Why `error` gives no value. `protected_regions`: the load skipped a `.prot`
// region, which can define a name.
std::string why_no_value(const EvalError& error, bool protected_regions);

std::string statistical_nominal(std::string_view function);
// `asin` or `acos` of `argument`, out of -1 to 1, read as 0
std::string reset_to_zero(std::string_view function, double argument);
// `time` or `hertz` read as 0
std::string reads_zero(std::string_view name);
// A text that reads `temper` = `value`, which comes from `source`
std::string uses_temper(double value, std::string_view source);
// A value that calls a function chosen by the order in which HSPICE creates
// the instances (InstanceOrder::Decision).
std::string creation_order(const InstanceOrder::Decision& decision);

} // namespace spice::query
