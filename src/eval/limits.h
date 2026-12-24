// The limits of one evaluation.
#pragma once

#include <cstddef>

namespace spice {

// How deeply one evaluation nests: an expression inside another one counts for
// one, also across levels and calls, and a parameter that is followed for
// kNameNesting, since it takes that many times the stack. Past kMaxEvalNesting
// the evaluation stops at the next name and starts again there (evaluation.h).
constexpr std::size_t kNameNesting = 4;
constexpr std::size_t kMaxEvalNesting = 200;

// How deeply the calls that one text leads to nest, counted in the same way
// from that text on. Past this a call is an error.
constexpr std::size_t kMaxCallNesting = 400;

// How many different calls of functions defined with `.param f(x)` one
// evaluation can compute. Calls that each call the next ones with new
// values take exponential time.
constexpr std::size_t kMaxCalls = std::size_t{1} << 22;

// How many steps the expression for a simulator takes: one for each call that it writes out, and
// one for each part of an argument, at each place where the body of a function reads it. The
// arguments of calls inside each other can double at each call.
constexpr std::size_t kMaxWrittenSteps = std::size_t{1} << 18;

// How many calls of functions defined with `.param f(x)` can be inside each
// other.
constexpr std::size_t kMaxCallDepth = 64;

} // namespace spice
