// The answer of `net_info` for a net as it is written in its scope.
#pragma once

#include <cstdint>
#include <string_view>

#include "query/answers.h"
#include "query/nets/chain.h"

namespace spice::query {

// The answer for one net, with what a trace starts from
struct NetAnswer {
    NetInfo info;
    std::uint32_t key = 0; // the key of the net (netkey.h)
    // The chain of the scope of the answer; its caveats are also in
    // `info.caveats`
    Chain chain;
};

// Whether `net_at` has an answer
enum class NetLookup : std::uint8_t {
    Found,
    NoSuchNet, // the scope has no net of that name: the error gives the close names
    Failed,    // any other error: the scope path, the net name, the page
};

// Sets `answer` to the answer of `net_info` for the net `net` as written
// in the instance `scope_path`.
NetLookup net_at(const Database& db, std::string_view scope_path, std::string_view net,
                 NetView view, const Page& page, NetAnswer& answer, QueryError& error);

} // namespace spice::query
