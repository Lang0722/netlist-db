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

// The text `text` on one line, as answers show it: without the `+` at the
// start of its lines, its `$` comments and its `*` comment lines, except
// inside quotes (see `one_line`). A text right after a `'` (the text of a
// quoted value, kept without its quotes) starts inside quotes.
std::string span_text(const Database& db, TextRef text);

// The value of the parameter `p` for answers: its text (`span_text`),
// else its number, else nothing. With its name: `name_text`.
std::string param_shown(const Database& db, const ParamDef& p);
NameText name_text(const Database& db, const ParamDef& p);

// `text` between backticks, as a message names a word of the deck
std::string ticked(std::string_view text);

// An instance path as answers name it: `the top level` for the root (an
// empty path), else the path between backticks
std::string instance_at(std::string_view path);

// `one` when `count` is 1, else `many`
const char* plural(std::size_t count, const char* one, const char* many);

// `items` with `separator` between them
std::string join(const std::vector<std::string>& items, std::string_view separator);

// The first `max` of `items` with `, ` between them, then how many more
// there are (`and 3 more`): a list inside a sentence
std::string capped_list(const std::vector<std::string>& items, std::size_t max);

// The name of the definition `id` in answers: its name after the names of
// the definitions that it is written inside, joined by `>` (`outer>cell`).
// The root is `(top level)`.
std::string def_name(const Database& db, DefId id);

// The name in answers of the role `role` of a pin. A pin of an X line has
// the port name of `ports`, the definition that the line binds to; with
// no port names (`ports` is null, or has fewer ports) it is `n1`, `n2`,
// ...
std::string role_name(const Database& db, const PinRole& role, const Def* ports);

// Where a line of the definition `def` is, in a diagnostic: `at the top
// level`, or "in subckt `x`"
std::string def_place(const Database& db, DefId def);

} // namespace spice::query
