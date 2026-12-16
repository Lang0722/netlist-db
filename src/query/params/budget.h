// The budget of one call of the resolution of parameters: how deep names
// may nest, how large the expressions being evaluated may be, how many
// expressions and X lines one call may read, the work it has done, and
// the thread with the stack that this budget needs.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

#include "query/answers.h"

namespace spice::query {

// Name references nested deeper than this (a name whose text uses a name
// whose text uses ...) are not resolved, so that no deck can overflow the
// stack.
constexpr std::size_t kMaxDepth = 256;

// The largest sum of the heights of the expressions being evaluated: each
// level of an expression is a frame of the evaluator.
constexpr std::size_t kMaxHeight = 2048;

// The most expressions that one call evaluates (each definition of a
// name, each function call with new arguments, each word of a source). A
// deck whose functions call each other with ever new arguments
// (`fi(x)='f{i-1}(2*x)+f{i-1}(2*x+1)'`) needs work that doubles with each
// level; this bound keeps one call to about 0.3 s and 100 MB.
constexpr std::size_t kMaxEvals = 100000;

// The most X lines that the creation-order walks read in one call, over
// all of them; after that, the check is not done (funcs.h).
constexpr std::size_t kMaxSticky = 4000000;

// The budget of one call, and the work done so far.
//
// The work is a count of steps (the items of lists read, memo lookups,
// evaluations, X lines walked): it grows linearly with the size of the
// deck and of the expressions that the call reads.
class Budget {
  public:
    // Counts `n` steps of work
    void step(std::size_t n) { work_ += n; }
    std::uint64_t work() const { return work_; }

    // Counts one more expression to evaluate; false past kMaxEvals.
    bool take_eval();

    // Whether an expression of height `height` fits, with `depth` names
    // and functions being evaluated
    bool fits(std::size_t depth, std::size_t height) const {
        return depth < kMaxDepth && height_ + height <= kMaxHeight;
    }
    // An expression of height `height` starts being evaluated, and ends
    void push_height(std::size_t height) { height_ += height; }
    void pop_height(std::size_t height) { height_ -= height; }

    // Counts `n` X lines read by a creation-order walk; true past
    // kMaxSticky in this call.
    bool sticky_over(std::size_t n);

  private:
    std::uint64_t work_ = 0;
    std::size_t evals_ = 0;         // the expressions evaluated so far
    std::size_t height_ = 0;        // of the expressions being evaluated
    std::size_t sticky_visits_ = 0; // the X lines that the walks read
};

// Runs `work` on a thread with a stack of 64 MiB, and waits for it. Names
// are resolved recursively, up to kMaxDepth levels of a few KiB each,
// whatever the stack of the caller: a thread that is not the main thread
// has 512 KiB on macOS (a Python thread, for one). Only the pages that are
// used are committed. False when the thread cannot be started.
bool on_big_stack(const std::function<void()>& work);

// `on_big_stack` for a query: what `query` returns. False with an error
// when the thread cannot be started.
bool query_on_big_stack(const std::function<bool()>& query, QueryError& error);

} // namespace spice::query
