// The limits of a walk that follows the include lines of a deck.
//
// The parser reads each file once. A walk in the order of the deck reads
// a file again at each line that includes it, so files that each include
// the next one twice expand to 2^n copies: the walk stops following
// includes when it took in too much text.
#pragma once

#include <cstddef>

#include "messages.h"
#include "spice/tree.h"

namespace spice {

class IncludeLimits {
  public:
    // The limits for a deck whose files have `total_text` bytes in all
    // (each file counted once): 16 copies of every file and 1 GiB more.
    explicit IncludeLimits(std::size_t total_text)
        : room_(total_text * 16 + (std::size_t{1} << 30)) {}

    enum class Step {
        Follow,
        Skip,        // the include is skipped, and `error` says why
        SkipQuietly, // the include is skipped, and an earlier error said why
    };

    // The step at an include of a file of `size` bytes, with `depth` files
    // in the chain of includes above it.
    Step step(std::size_t depth, std::size_t size, Diagnostic& error) {
        if (past_room_) return Step::SkipQuietly;
        if (depth >= kMaxIncludeDepth) {
            error = messages::include_chain_too_long(kMaxIncludeDepth);
            return Step::Skip;
        }
        if (size > room_) {
            past_room_ = true;
            error = messages::includes_too_big();
            return Step::Skip;
        }
        room_ -= size;
        return Step::Follow;
    }

  private:
    std::size_t room_;       // how much text the walk can still take in
    bool past_room_ = false; // the walk took in too much text
};

} // namespace spice
