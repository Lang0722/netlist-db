// The answer `devices`: the devices of the flat circuit, one by one, with their values computed.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

// Those in the instance `path` and in the instances below it (empty: the whole circuit), of the
// kind `kind` (empty: every kind). An instance comes before those in it, and has its devices by
// type. A page costs its rows and a look at the cells, not a walk to where it starts.
//
// `nets`: only the devices that have a pin on each of these nets, through all the ports of the
// hierarchy. A net is a name in the instance `path` or from the root: `clk`, `xa.n1`, or with the
// pin that is to be on it, `g=clk`. (docs/QUERIES.md, "The devices on a net")
bool devices(const Session& session, std::string_view path, std::string_view kind,
             const std::vector<std::string>& nets, const Page& page, Devices& answer,
             QueryError& error);

} // namespace spice::query
