// The limits of one evaluation.
#pragma once

#include <cstddef>

namespace spice {

// How deeply one evaluation nests, also across levels and calls: an expression
// inside another one counts for one, and a parameter that is followed for
// kNameNesting, since it takes that many times the stack. Past kMaxEvalNesting
// the evaluation stops at the next name (evaluation.h), and past
// kMaxCallNesting a call is an error.
constexpr std::size_t kNameNesting = 4;
constexpr std::size_t kMaxEvalNesting = 400;
constexpr std::size_t kMaxCallNesting = 800;

// How many different calls of functions defined with `.param f(x)` one
// evaluation can compute. Calls that each call the next ones with new
// values take exponential time.
constexpr std::size_t kMaxCalls = std::size_t{1} << 22;

// How deeply calls of functions defined with `.param f(x)` can nest.
constexpr std::size_t kMaxCallDepth = 64;

} // namespace spice
