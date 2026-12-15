// The queries about definitions.
#pragma once

#include <string_view>

#include "query/answers.h"
#include "query/model.h"

namespace spice::query {

// The text of the subckt `name` as its file writes it, from its `.subckt`
// line to its `.ends` line, as a page of lines. The text stops at the
// line of its last byte that is not white space, so a definition with no
// `.ends` stops before the `.end` line.
bool subckt_text(const Database& db, std::string_view name, const Page& page, SubcktText& answer,
                 QueryError& error);

} // namespace spice::query
