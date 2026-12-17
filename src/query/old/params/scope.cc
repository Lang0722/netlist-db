#include "query/old/params/scope.h"

#include "query/old/model.h"
#include "query/old/paths/walk.h"
#include "query/old/show.h"
#include "text/chars.h"

namespace spice::query::old {

namespace {

// The scope of `def`, the definition that the load named as the top or
// one that it is written inside. It has no instance path: `(outer>deep)`.
Scope top_scope(const Database& db, DefId def) {
    Scope scope;
    scope.def = def;
    if (def != kRoot) scope.path = "(" + def_name(db, def) + ")";
    return scope;
}

} // namespace

std::vector<Scope> path_scopes(const Database& db, const Walk& walked, LastLine last) {
    const DefId root = walked.levels[0].def();
    std::vector<DefId> outer{root}; // the root, then the definitions around it
    for (DefId parent = db.def(root).parent; parent != kNoDef && parent != kRoot;
         parent = db.def(parent).parent) {
        outer.push_back(parent);
    }

    std::vector<Scope> scopes;
    scopes.reserve(walked.levels.size() + outer.size() + 1);
    if (root != kRoot) scopes.push_back(top_scope(db, kRoot));
    for (std::size_t k = outer.size(); k-- > 0;) scopes.push_back(top_scope(db, outer[k]));

    std::string path;
    auto add = [&](const PathLevel& level) {
        if (!path.empty()) path += '.';
        path += ascii_lower(db.name(db.def(level.x.holder).elements[level.x.elem].name));
        scopes.push_back(Scope{level.def(), level.x, path});
    };
    for (std::size_t k = 1; k < walked.levels.size(); ++k) add(walked.levels[k]);
    if (last == LastLine::Instance && walked.end == Walk::End::Instance) add(walked.end_instance);
    return scopes;
}

} // namespace spice::query::old
