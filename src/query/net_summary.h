// `net_summary`: what is on a net, however large it is: its pins by kind, the cells that it goes
// to, and how they are spread over the blocks of one level. docs/QUERIES.md, "What is on a net".
#pragma once

#include <string_view>

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// `net` is a net of the instance `scope_path` (empty: the root) or below it, or a full name from
// the root. The pins in that instance and below are counted. The parts are the lines of that
// instance, or, where the net is only in one block, those of that block. `as_written`: a net ends
// at a source of 0 V (Session::with_nets); else the one behind it is the same net.
bool net_summary(const Session& session, std::string_view scope_path, std::string_view net,
                 const Page& page, NetSummary& answer, QueryError& error, bool as_written = false);

} // namespace spice::query
