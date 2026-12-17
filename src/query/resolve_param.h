// The answer `resolve_param`: the value of a parameter in the scope of an
// instance, and why it is that value.
#pragma once

#include <string_view>

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// `name` (`temper` too) as the instance `scope_path` reads it (empty: the
// top level, also in a deck of definitions alone)
bool resolve_param(const Session& session, std::string_view scope_path, std::string_view name,
                   Resolved& answer, QueryError& error);

} // namespace spice::query
