// Why a value has none, and the caveats on a value: the wording of the
// answers about parameters and elements. The rules are the engine's
// (spice/eval.h).
#pragma once

#include <string>
#include <string_view>

#include "hier/order.h"
#include "spice/eval.h"

namespace spice::query {

// Why `error` gives no value. `has_encrypted`: the deck has an encrypted block,
// which can define a name.
std::string why_no_value(const EvalError& error, bool has_encrypted);
// Of a value that can be a word (`modeltype=rlgc`)
constexpr const char* kIsWord = "the value is a word, not a number";
constexpr const char* kIsInfinity = "the value is infinity";

// The value of a function whose value varies: `agauss`, `opt1`
std::string nominal_value_of(std::string_view function);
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
