// `net_info`: the pins on a net of one instance, with their roles. Nets are
// the engine's (elab/instance_nets.h); rules measured on HSPICE:
// golden/NOTES.md, "Nodes and nets".
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/nets.h"
#include "query/session.h"

namespace spice::query {

// The pins on `net` (any letter case) in the instance `scope_path` (empty:
// the root, or the top level of a deck of definitions alone). For ground and
// `.global` nets, the pins in this scope only. `net` can also be a full node
// name below the scope (`x1.xm1.n1`).
bool net_info(const Session& session, std::string_view scope_path, std::string_view net,
              NetView view, const Page& page, NetInfo& answer, QueryError& error);

// A net found for `net_info`, with what a trace starts from
struct NetAnswer {
    NetInfo info;
    NetChain chain; // its caveats are also in `info.caveats`
    std::string key;
    // The notes of the full-name reading, also the first caveats of `info`
    std::vector<std::string> notes;
};

// `net_info` with what a trace starts from. When the scope has no net `net`
// and `net` holds a `.`, it is read as a full node name below the scope; a
// net name can hold a `.` too, so each `.` is tried, the last first (golden
// `node_dotted_in_subckt`). HSPICE joins nets with one full name (golden
// `node_dotted_collision`, `node_dotted_two_splits_a`); the answer does not,
// so a caveat names the other nets.
bool net_by_full_name(NetQuestion& question, std::string_view scope_path, std::string_view net,
                      NetView view, const Page& page, NetAnswer& answer, QueryError& error);

} // namespace spice::query
