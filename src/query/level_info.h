// `level_info`: what is in an instance, one level deep: its ports with the side that drives them,
// and its lines with their nets, where buses and arrays are one row each. docs/QUERIES.md, "What is
// in a block".
#pragma once

#include <string_view>

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// Of the instance `path` (empty: the root). Which pins are inputs and which are outputs is read
// from the transistors in the cells.
bool level_info(const Session& session, std::string_view path, const Page& page, LevelInfo& answer,
                QueryError& error);

} // namespace spice::query
