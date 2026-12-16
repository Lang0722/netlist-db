// `trace_net`: where a net goes through ports.
#pragma once

#include <cstdint>
#include <string_view>

#include "query/answers.h"
#include "query/model.h"

namespace spice::query {

// Sets `answer` to where the net `net` of the instance `scope_path` goes
// through ports, up to `depth` steps: down into the instances whose X
// lines have a pin on it (to the port of that pin), up from a port of the
// scope to the net of the parent on that pin, or both from every net
// reached. The steps are found breadth-first, the nearest first, each
// (instance, net) once. Ground and the `.global` names connect at every
// level by name, so the trace does not follow them. A trace that would
// find more than 100000 steps stops there, and is `truncated`.
//
// `net` can be an HSPICE full node name below the scope, as for
// `net_info`.
bool trace_net(const Database& db, std::string_view scope_path, std::string_view net,
               TraceDir direction, std::uint32_t depth, const Page& page, NetTrace& answer,
               QueryError& error);

} // namespace spice::query
