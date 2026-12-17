// The limits and the work count of one call of the resolution of
// parameters, and the big-stack thread that the recursion needs.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

#include "query/answers.h"

namespace spice::query::old {

// Names nested deeper than this are not resolved, so no deck overflows the
// stack.
constexpr std::size_t kMaxDepth = 256;

// The largest sum of the heights of the expressions being evaluated (one
// evaluator frame per level of a tree).
constexpr std::size_t kMaxHeight = 2048;

// The most expressions that one call evaluates. Functions that call each
// other with ever new arguments (`fi(x)='f{i-1}(2*x)+f{i-1}(2*x+1)'`) double
// the work at each level; this keeps a call to about 0.3 s and 100 MB.
constexpr std::size_t kMaxEvals = 100000;

// The most X lines that all creation-order walks of one call read; past it
// the check is not done (funcs.h).
constexpr std::size_t kMaxSticky = 4000000;

// The work is a count of steps (list items read, memo lookups, evaluations,
// X lines walked): linear in the size of the deck and of the expressions.
class Budget {
  public:
    void step(std::size_t n) { work_ += n; }
    std::uint64_t work() const { return work_; }

    // False past kMaxEvals
    bool take_eval();

    // `depth`: the names and functions being evaluated
    bool fits(std::size_t depth, std::size_t height) const {
        return depth < kMaxDepth && height_ + height <= kMaxHeight;
    }
    void push_height(std::size_t height) { height_ += height; }
    void pop_height(std::size_t height) { height_ -= height; }

    // Counts X lines read by a creation-order walk; true past kMaxSticky
    bool sticky_over(std::size_t n);

  private:
    std::uint64_t work_ = 0;
    std::size_t evals_ = 0;
    std::size_t height_ = 0; // of the expressions being evaluated
    std::size_t sticky_visits_ = 0;
};

// Runs `work` on a thread with a 64 MiB stack and waits for it: kMaxDepth
// levels of a few KiB each do not fit in the 512 KiB of a non-main thread on
// macOS (a Python thread). False when the thread cannot be started.
bool on_big_stack(const std::function<void()>& work);

// `on_big_stack` for a query; an error when the thread cannot be started.
bool query_on_big_stack(const std::function<bool()>& query, QueryError& error);

} // namespace spice::query::old
