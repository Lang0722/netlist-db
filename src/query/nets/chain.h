// The instances whose nets a query reads: the one that a scope path
// names, and the ones above it up to the root.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/paths/bind.h"

namespace spice::query {

// An instance whose nets are read: on the chain of the scope asked, or
// reached by a trace
struct NetScope {
    BindScope scope;
    std::string path; // its instance path, in lower case (empty: the root)
    // Whether it is on the chain of the scope asked, and its place there
    // (0: the root). A trace goes up only from such an instance.
    bool on_chain = false;
    std::size_t level = 0;

    DefId def() const { return scope.def; }
};

// One instance of the chain from the root to a scope
struct ChainLevel {
    NetScope at;
    ElemAt x; // the X line that makes it; not set for the root
};

// The chain of instances from the root to a scope, and the caveats of its
// path
struct Chain {
    std::vector<ChainLevel> levels; // the root first
    std::vector<std::string> caveats;
    // The scope is a level that an included DSPF flattens: the start of
    // its net names in the instance at the end
    // (`InstanceScope::flat_prefix`). Empty for an instance.
    std::string flat_prefix;

    // The scope at the end of the chain
    const NetScope& end() const { return levels.back().at; }
    // The net `asked` of the scope, as the instance at the end names it
    std::string local(std::string_view asked) const { return flat_prefix + std::string(asked); }
};

// Sets `chain` to the chain of the instance that `scope_path` names
// (empty: the root; in a deck of definitions alone, the top level). A
// device, or an X line with no visible definition, has no nets. A level
// that an included DSPF flattens has the nets of the instance that holds
// its names.
bool net_chain(const Database& db, std::string_view scope_path, Chain& chain, QueryError& error);

} // namespace spice::query
