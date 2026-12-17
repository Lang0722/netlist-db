// How answers and diagnostics write what the model holds: places, definition
// names, plurals, lists.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/old/model.h"

namespace spice::query::old {

// `path:line`
std::string file_line(std::string_view path, std::uint32_t line);

Loc loc_of(const Database& db, LocIdx loc);
std::string loc_text(const Database& db, LocIdx loc);

// `text` on one line (`one_line`); a text right after a `'` (a quoted value
// kept without its quotes) starts inside quotes.
std::string span_text(const Database& db, TextRef text);

// Its text (`span_text`), else its number, else nothing
std::string param_shown(const Database& db, const ParamDef& p);
NameText name_text(const Database& db, const ParamDef& p);

std::string ticked(std::string_view text);

// `the top level` for an empty path, else the path between backticks
std::string instance_at(std::string_view path);

const char* plural(std::size_t count, const char* one, const char* many);

std::string join(const std::vector<std::string>& items, std::string_view separator);

// The first `max` of `items` joined by `, `, then `and 3 more`
std::string capped_list(const std::vector<std::string>& items, std::size_t max);

// The qualified name (`outer>cell`); the root is `(top level)`.
std::string def_name(const Database& db, DefId id);

// A pin of an X line takes the port name of `ports`, the definition it binds
// to; without one (`ports` null or too short) it is `n1`, `n2`, ...
std::string role_name(const Database& db, const PinRole& role, const Def* ports);

// `at the top level`, or "in subckt `x`"
std::string def_place(const Database& db, DefId def);

} // namespace spice::query::old
