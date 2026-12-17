#include "query/old/nets/chain.h"

#include "query/old/dspf/element.h"
#include "query/old/paths/instance_scope.h"

namespace spice::query::old {

bool net_chain(const Database& db, std::string_view scope_path, Chain& chain, QueryError& error) {
    chain = Chain{};
    InstanceScope found;
    if (!instance_scope(db, scope_path, ScopeUse::Nets, found, error)) {
        return dspf::walk_failed(db, scope_path, error);
    }
    chain.caveats = std::move(found.caveats);
    chain.flat_prefix = std::move(found.flat_prefix);
    if (!found.has_walk) {
        // definitions alone: the top level
        chain.levels.push_back({NetScope{BindScope{}, "", true, 0}, ElemAt{}});
        return true;
    }
    const Walk& walked = found.walk;
    auto add = [&](const PathLevel& level) {
        const std::string path = walked.path.substr(0, level.name_length);
        chain.levels.push_back({NetScope{level.scope, path, true, chain.levels.size()}, level.x});
    };
    for (const PathLevel& level : walked.levels) add(level);
    if (walked.end == Walk::End::Instance) add(walked.end_instance);
    return true;
}

} // namespace spice::query::old
