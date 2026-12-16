// `net_info`: the pins on a net in one scope.
//
// A net is a name in the definition of its scope. Ground (`0`, `gnd`,
// `gnd!`, `ground`, any letter case: golden `ground_alias`) and the
// `.global` names (golden `global_net`) are one net at every level. The
// nodes that the `.connect` statements of a definition join are one net,
// named by the node that HSPICE keeps: the nets of a definition are read
// through its `DefNets` (netkey.h). An X line binds along the instance
// path (paths/walk.h), so its port names come from that binding. Nothing
// is expanded: a definition gets its pin index on its first query.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/nets/net_at.h"

namespace spice::query {

// Sets `answer` to the pins on the net `net` (any letter case) in the
// instance `scope_path` (empty: the root; in a deck of definitions alone,
// the top level), with their roles: device pins by type, and the port
// names of the definition that each X line binds to on this path. Ground
// and the `.global` names are one net at every level: the list holds the
// pins in this scope only.
//
// `net` can also be an HSPICE full node name below the scope
// (`x1.xm1.n1`, see `net_by_full_name`).
bool net_info(const Database& db, std::string_view scope_path, std::string_view net, NetView view,
              const Page& page, NetInfo& answer, QueryError& error);

// `net_info` for `net` in `scope_path`, with what a trace starts from.
//
// When the scope has no net `net` and `net` holds a `.`, `net` is read as
// an HSPICE full node name below the scope: an instance path below
// `scope_path`, a `.`, and a net of that instance. A net name can hold a
// `.` too, so each `.` is tried, the last one first: HSPICE finds
// `x1.n.1` as the net `n.1` of `x1` (golden `node_dotted_in_subckt`).
// HSPICE joins the nets that have one full name into one node (golden
// `node_dotted_collision`, `node_dotted_two_splits_a`), which the model
// does not do: a caveat names each other net with the full name of the
// answer.
//
// `notes` gets the caveats that the reading of the name adds; they are
// also the first caveats of the answer.
bool net_by_full_name(const Database& db, std::string_view scope_path, std::string_view net,
                      NetView view, const Page& page, NetAnswer& answer,
                      std::vector<std::string>& notes, QueryError& error);

} // namespace spice::query
