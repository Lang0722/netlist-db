// How the answers show what they name: definitions, places, element kinds,
// counted words, and the line of a statement.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "spice/netlist.h"

namespace spice::query {

// The qualified name (`outer>cell`), or `(top level)` for null
std::string def_name(const SubcktDef* def);
// `at the top level`, or `in subckt `outer>cell``
std::string def_place(const SubcktDef* def);
// `resistor`, ..., `mosfet`, `instance` (an X line), else the first letter
// of the name in lower case (`e`), else `other`
std::string kind_name(RecordKind kind, std::string_view name);
// The type of a device in the totals: `kind_name` of a letter
std::string kind_name(RecordKind kind, char letter);

std::string ticked(std::string_view text);
const char* plural(std::size_t count, const char* one, const char* many);
// `2 X lines`: the count and the noun, plural when not 1
std::string counted(std::size_t count, const char* one, const char* many);

// The line of `text` that holds the byte `at`, without white space around
// it, cut to 120 characters (`...` added)
std::string line_at(std::string_view text, std::size_t at);

} // namespace spice::query
