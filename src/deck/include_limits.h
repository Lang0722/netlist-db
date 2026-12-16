// The limits of a walk that follows the include lines of a deck. Such a walk
// reads a file again at each line that includes it, so files that each
// include the next one twice expand to 2^n copies.
#pragma once

#include <cstddef>

#include "messages.h"
#include "spice/tree.h"

namespace spice {

class IncludeLimits {
  public:
    // `total_text`: the bytes of all files, each counted once. The room is
    // 16 copies of every file and 1 GiB more.
    explicit IncludeLimits(std::size_t total_text)
        : room_(total_text * 16 + (std::size_t{1} << 30)) {}

    enum class Step {
        Follow,
        Skip,        // the include is skipped, and `error` says why
        SkipQuietly, // the include is skipped, and an earlier error said why
    };

    // `depth`: the files in the chain of includes above it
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
    std::size_t room_; // how much text the walk can still take in
    bool past_room_ = false;
};

} // namespace spice
