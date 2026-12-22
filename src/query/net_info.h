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

// The net that a question names
struct AskedNet {
    NetChain chain;
    FoundNet found;
    std::string local;              // the name asked, as the instance names it
    std::string shown;              // the name for the answer
    std::vector<std::string> notes; // of the full-name reading
};

// Finds the net that `net_info` and a trace answer for. When the scope has no
// net `net` and `net` holds a `.`, it is read as a full node name below the
// scope; a net name can hold a `.` too, so each `.` is tried, the last first
// (golden `node_dotted_in_subckt`). HSPICE joins nets with one full name
// (golden `node_dotted_collision`, `node_dotted_two_splits_a`); the answer
// does not, so a note names the other nets.
bool find_asked_net(NetQuestion& question, std::string_view scope_path, std::string_view net,
                    NetView view, AskedNet& asked, QueryError& error);

} // namespace spice::query
