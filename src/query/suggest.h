// The names an answer gives when a name names nothing, and the globs of a
// filter.
#pragma once

#include <string_view>

#include "hier/roots.h"
#include "query/answers.h"

namespace spice::query {

// Whether `text` (in lower case) matches all of `pattern`: `*` any run of
// characters, `?` one, a letter in any case
bool glob_matches(std::string_view pattern, std::string_view text);

// Sets `error`, and false, when `found` is no one definition for `name`:
// "no subckt named `name`" with the closest names (or the nested definitions
// of the name, when there are several)
bool subckt_found(const FoundDefinition& found, std::string_view name, QueryError& error);

} // namespace spice::query
