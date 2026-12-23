// The answer `devices`: the devices of the flat circuit, one by one, with their values computed.
#pragma once

#include <string_view>

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// Those in the instance `path` and in the instances below it (empty: the whole circuit), of the
// kind `kind` (empty: every kind). An instance comes before those in it, and has its devices by
// type. A page costs its rows and a look at the cells, not a walk to where it starts.
bool devices(const Session& session, std::string_view path, std::string_view kind,
             const Page& page, Devices& answer, QueryError& error);

} // namespace spice::query
