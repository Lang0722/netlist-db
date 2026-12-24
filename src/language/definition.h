// The answer `definition`: where the name at a place is defined, in the
// contexts of its level (lookup.h). Several places: the bins of a model, or
// the definitions that different contexts find, the first context first.
#pragma once

#include <optional>
#include <vector>

#include "language/answers.h"
#include "language/asked.h"

namespace spice::language {

struct Definition {
    std::optional<Waits> waits;
    bool asks = false; // the word at the place asks for something
    Asked asked;       // in the deck that answers
    const LanguageDeck* deck = nullptr;
    std::vector<Target> found;
};

// In the deck of the first place that finds a definition
Definition definition(const std::vector<Place>& places, bool wait);

} // namespace spice::language
