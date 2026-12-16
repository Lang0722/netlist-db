// The query `resolve_param`: the value of a parameter as an instance sees
// it, with its chain.
#pragma once

#include <string_view>

#include "query/answers.h"
#include "query/model.h"

namespace spice::query {

// The value of the parameter `name` (any letter case) as seen in the scope
// of the instance `scope_path` (empty: the top level), under `.option
// parhier`, with its chain. `temper` is the temperature of the circuit.
//
// False with an error when the path names no instance, and with a "not
// found" error that suggests the close names when no definition of `name`
// is visible on the path. A value that cannot be computed is an answer:
// `unresolved` says why.
bool resolve_param(const Database& db, std::string_view scope_path, std::string_view name,
                   Resolved& answer, QueryError& error);

} // namespace spice::query
