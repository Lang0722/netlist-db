// The limits of one evaluation.
#pragma once

#include <cstddef>

namespace spice {

// How many parameters one level follows in a chain (`a='b'`, `b='c'`, ...)
// before the evaluation starts again from the far name.
constexpr std::size_t kMaxChain = 100;

// How deeply one evaluation nests, also across levels and calls, before it
// starts again from the far name. A parameter that is followed counts for
// one, and so does an expression inside another one. This keeps the stack
// of the program small.
constexpr std::size_t kMaxEvalDepth = 500;

// How many different calls of functions defined with `.param f(x)` one
// evaluation can compute. Calls that each call the next ones with new
// values take exponential time.
constexpr std::size_t kMaxCalls = std::size_t{1} << 22;

// How deeply calls of functions defined with `.param f(x)` can nest.
constexpr std::size_t kMaxCallDepth = 64;

} // namespace spice
