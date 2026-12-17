// The answer of `net_info` for a net as written in its scope
#pragma once

#include <cstdint>
#include <string_view>

#include "query/answers.h"
#include "query/old/nets/chain.h"

namespace spice::query::old {

// With what a trace starts from
struct NetAnswer {
    NetInfo info;
    std::uint32_t key = 0; // netkey.h
    Chain chain;           // its caveats are also in `info.caveats`
};

enum class NetLookup : std::uint8_t {
    Found,
    NoSuchNet, // the scope has no net of that name: the error gives the close names
    Failed,    // any other error: the scope path, the net name, the page
};

NetLookup net_at(const Database& db, std::string_view scope_path, std::string_view net,
                 NetView view, const Page& page, NetAnswer& answer, QueryError& error);

} // namespace spice::query::old
