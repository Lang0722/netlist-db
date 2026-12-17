// The answer `scopes`: the instance paths in which a place is read, for the
// values that a hover or the hints of a document show (spice/query.h answers
// them by path).
#pragma once

#include <string>
#include <vector>

#include "language/answers.h"

namespace spice::language {

struct Scopes {
    Waits waits;
    bool found = false; // the place is in a level of the deck
    std::uint32_t level = 0;
    How how = How::TopLevel;
    bool more = false;
    // TopLevel: the top level (an empty path); Instances: the instance paths
    std::vector<std::string> paths;
    // Written: the subckt of the level, as `find_definition` reads its name
    std::string subckt;
};

Scopes scopes_at(const Place& place, bool wait);

} // namespace spice::language
