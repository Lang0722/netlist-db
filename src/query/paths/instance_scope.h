// The scope that an instance path names, for the queries that read the
// parameters or the nets of an instance.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "query/paths/walk.h"

namespace spice::query {

// What a caller of `instance_scope` reads in the scope; it words the
// errors.
enum class ScopeUse : std::uint8_t {
    Params, // `resolve_param`
    Nets,   // `net_info`, `trace_net`
};

struct InstanceScope {
    // False for the top level of a deck of definitions alone: it has
    // parameters and nets, and no instance.
    bool has_walk = false;
    Walk walk;
    // The caveats of the path: those of the walk, then `path_caveats`
    std::vector<std::string> caveats;
    // For a level that an included DSPF flattens: the start of the names
    // of the scope in the instance of `walk` (`xb0/`; flat.h). Empty for
    // an instance.
    std::string flat_prefix;
};

// The instance that `path` names (empty: the root; in a deck of
// definitions alone, the top level), as a scope for `used`. A device, or
// an X line with no visible definition, is not a scope. A level that an
// included DSPF flattens is a scope for the nets, in the instance that
// holds its names; it has no parameters of its own.
bool instance_scope(const Database& db, std::string_view path, ScopeUse used,
                    InstanceScope& scope, QueryError& error);

} // namespace spice::query
