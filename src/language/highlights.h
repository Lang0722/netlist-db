// The answer `highlights`: the places of the document of a place that name
// what the word there names, for an editor to mark: where it is defined (in
// the document) and its uses; for a net, its nodes in its cell.
#pragma once

#include <optional>
#include <vector>

#include "language/answers.h"

namespace spice::language {

struct Highlight {
    std::uint32_t file = 0;
    Span span;
    bool defined = false; // where the name is defined
};

struct Highlights {
    std::optional<Waits> waits;
    std::vector<Highlight> marks;
};

// In the deck of `place` alone
Highlights highlights(const Place& place, bool wait);

} // namespace spice::language
