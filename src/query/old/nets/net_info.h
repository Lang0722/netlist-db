// `net_info`: the pins on a net in one scope. A net is a name in the
// definition of its scope, read through its `DefNets` (netkey.h). Rules
// measured on HSPICE: golden/NOTES.md, "Nodes and nets".
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/old/nets/net_at.h"

namespace spice::query::old {

// The pins on `net` (any letter case) in the instance `scope_path` (empty:
// the root, or the top level of a deck of definitions alone), with their
// roles. For ground and `.global` names, the pins in this scope only.
// `net` can also be a full node name below the scope (`x1.xm1.n1`).
bool net_info(const Database& db, std::string_view scope_path, std::string_view net, NetView view,
              const Page& page, NetInfo& answer, QueryError& error);

// `net_info`, with what a trace starts from. When the scope has no net `net`
// and `net` holds a `.`, it is read as a full node name below the scope.
// A net name can hold a `.` too, so each `.` is tried, the last first
// (golden `node_dotted_in_subckt`). HSPICE joins nets with one full name
// (golden `node_dotted_collision`, `node_dotted_two_splits_a`); the model
// does not, so a caveat names the other nets. `notes`: those caveats, also
// the first of the answer.
bool net_by_full_name(const Database& db, std::string_view scope_path, std::string_view net,
                      NetView view, const Page& page, NetAnswer& answer,
                      std::vector<std::string>& notes, QueryError& error);

} // namespace spice::query::old
