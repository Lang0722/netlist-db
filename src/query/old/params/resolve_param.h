// The query `resolve_param`: the value of a parameter as an instance sees
// it, with its chain.
#pragma once

#include <string_view>

#include "query/answers.h"
#include "query/old/model.h"

namespace spice::query::old {

// `scope_path` empty: the top level. False with an error when the path names
// no instance or no definition of `name` is visible (the error suggests close
// names); a value that cannot be computed is an answer with `unresolved`.
bool resolve_param(const Database& db, std::string_view scope_path, std::string_view name,
                   Resolved& answer, QueryError& error);

} // namespace spice::query::old
