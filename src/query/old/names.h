// Matching names: the filter of the list queries, and the close names
// that a "not found" answer suggests.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spice::query::old {

// `*` stands for any characters and `?` for one, in any letter case.
bool glob_matches(std::string_view pattern, std::string_view text);

// Levenshtein distance, in any letter case
std::size_t edit_distance(std::string_view a, std::string_view b);

// A name that can be suggested: `key` is compared, `shown` is given.
struct SuggestedName {
    std::string_view key;
    std::string shown;
};

// At most 5 names close to `wanted`, closest first, then those that hold
// `wanted` (when it has 3 characters or more).
std::vector<std::string> suggest_names(std::string_view wanted,
                                       const std::vector<SuggestedName>& names);

// Whether `suggest_names` can give `key` for `wanted`
bool is_close_name(std::string_view wanted, std::string_view key);

} // namespace spice::query::old
