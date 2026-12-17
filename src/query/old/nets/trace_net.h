// `trace_net`: where a net goes through ports.
#pragma once

#include <cstdint>
#include <string_view>

#include "query/answers.h"
#include "query/old/model.h"

namespace spice::query::old {

// Up to `depth` steps, breadth-first, each (instance, net) once: down into
// the X lines with a pin on the net, up from a port to the parent's net, or
// both. Ground and `.global` names connect by name and are not followed.
// Over 100000 steps, the trace stops and is `truncated`. `net` can be a
// full node name below the scope, as for `net_info`.
bool trace_net(const Database& db, std::string_view scope_path, std::string_view net,
               TraceDir direction, std::uint32_t depth, const Page& page, NetTrace& answer,
               QueryError& error);

} // namespace spice::query::old
