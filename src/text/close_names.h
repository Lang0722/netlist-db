// The names close to a name that names nothing, for a "did you mean".
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace spice {

// A name that can be given: `key` is compared, `shown` is given.
struct NameChoice {
    std::string_view key;
    std::string shown;
};

// At most 5 shown names, without repeats: first those whose key is at most
// max(|wanted| / 3, 1) edits from `wanted` (in any letter case), the closest
// first, then those whose key holds `wanted` (when it has 3 characters or
// more); in a tie, by the shown text.
std::vector<std::string> closest_names(std::string_view wanted,
                                       const std::vector<NameChoice>& names);

} // namespace spice
