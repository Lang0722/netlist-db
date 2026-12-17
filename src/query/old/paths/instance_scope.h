// The scope that an instance path names, for the queries that read the
// parameters or the nets of an instance
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "query/old/paths/walk.h"

namespace spice::query::old {

// What the caller reads in the scope: it words the errors
enum class ScopeUse : std::uint8_t {
    Params, // `resolve_param`
    Nets,   // `net_info`, `trace_net`
};

struct InstanceScope {
    // False for the top level of a deck of definitions alone
    bool has_walk = false;
    Walk walk;
    // Those of the walk, then `path_caveats`
    std::vector<std::string> caveats;
    // For a level that an included DSPF flattens: the start of its names in
    // the instance of `walk` (`xb0/`). Empty for an instance.
    std::string flat_prefix;
};

// Empty `path`: the root, or the top level of a deck of definitions alone.
// A device, or an X line with no visible definition, is not a scope. A level
// that an included DSPF flattens is a scope for the nets only.
bool instance_scope(const Database& db, std::string_view path, ScopeUse used,
                    InstanceScope& scope, QueryError& error);

} // namespace spice::query::old
