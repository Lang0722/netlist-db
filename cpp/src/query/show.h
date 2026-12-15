// How answers and diagnostics write what the model holds: a place
// (`file:line`), the name of a definition, the place of a line (`at the
// top level`, "in subckt `x`"), the plural of a word, a list.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/model.h"

namespace spice::query {

// `path:line`
std::string file_line(std::string_view path, std::uint32_t line);

// The line `loc` for an answer, and as `path:line`
Loc loc_of(const Database& db, LocIdx loc);
std::string loc_text(const Database& db, LocIdx loc);

// `one` when `count` is 1, else `many`
const char* plural(std::size_t count, const char* one, const char* many);

// `items` with `separator` between them
std::string join(const std::vector<std::string>& items, std::string_view separator);

// The name of the definition `id` in answers: its name after the names of
// the definitions that it is written inside, joined by `>` (`outer>cell`).
// The root is `(top level)`.
std::string def_name(const Database& db, DefId id);

// Where a line of the definition `def` is, in a diagnostic: `at the top
// level`, or "in subckt `x`"
std::string def_place(const Database& db, DefId def);

} // namespace spice::query
