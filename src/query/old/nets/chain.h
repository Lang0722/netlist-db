// The chain of instances from the root to the one a scope path names
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/old/paths/bind.h"

namespace spice::query::old {

// On the chain of the scope asked, or reached by a trace
struct NetScope {
    BindScope scope;
    std::string path; // lower case; empty for the root
    bool on_chain = false; // a trace goes up only from such an instance
    std::size_t level = 0; // on the chain; 0 for the root

    DefId def() const { return scope.def; }
};

struct ChainLevel {
    NetScope at;
    ElemAt x; // the X line that makes it; not set for the root
};

struct Chain {
    std::vector<ChainLevel> levels; // the root first
    std::vector<std::string> caveats;
    // For a level that an included DSPF flattens: the start of its net names
    // in the instance at the end (`InstanceScope::flat_prefix`)
    std::string flat_prefix;

    const NetScope& end() const { return levels.back().at; }
    // As the instance at the end names it
    std::string local(std::string_view asked) const { return flat_prefix + std::string(asked); }
};

// A device, or an X line with no visible definition, has no nets. A level
// that an included DSPF flattens has the nets of the instance that holds
// its names.
bool net_chain(const Database& db, std::string_view scope_path, Chain& chain, QueryError& error);

} // namespace spice::query::old
