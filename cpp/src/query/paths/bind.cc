#include "query/paths/bind.h"

#include <unordered_set>

namespace spice::query {

namespace {

// The lookup scopes `scopes` (the nearest first) without those that
// change no lookup: a scope is kept when it is the nearest one for a name
// that it nests. A lookup takes the nearest scope that nests the name, so
// a scope that is dropped is never taken. A context is at most as long as
// the number of names that are nested somewhere, so a deep chain of
// scopes that nest the same names has short contexts.
std::vector<DefId> lookup_context(const Database& db, const std::vector<DefId>& scopes) {
    std::unordered_set<std::uint32_t> covered; // the names that a nearer scope nests
    std::vector<DefId> context;
    for (DefId scope : scopes) {
        bool nearest_for_a_name = false;
        for (DefId nested : db.def(scope).nested) {
            const Sym name = db.def(nested).name;
            if (db.def_named(scope, name) == kNoDef) continue;
            if (covered.insert(name.index).second) nearest_for_a_name = true;
        }
        if (nearest_for_a_name) context.push_back(scope);
    }
    return context;
}

} // namespace

DefId bind_in(const Database& db, DefId def, const std::vector<DefId>& context, Sym callee) {
    if (!db.hier.defs[def.index].hot) return db.def_named(kRoot, callee);
    DefId found = def != kRoot ? db.def_named(def, callee) : kNoDef;
    for (std::size_t k = 0; found == kNoDef && k < context.size(); ++k) {
        found = db.def_named(context[k], callee);
    }
    return found != kNoDef ? found : db.def_named(kRoot, callee);
}

BindScope child_scope(const Database& db, const BindScope& scope, DefId target) {
    BindScope child;
    child.def = target;
    if (!db.hier.defs[target.index].hot) return child;
    if (!context_below(db, scope.def, scope.context, child.context)) child.context = scope.context;
    return child;
}

bool context_below(const Database& db, DefId def, const std::vector<DefId>& context,
                   std::vector<DefId>& below) {
    if (!db.hier.defs[def.index].scoped) return false;
    std::vector<DefId> scopes{def};
    scopes.insert(scopes.end(), context.begin(), context.end());
    below = lookup_context(db, scopes);
    return true;
}

std::vector<DefId> root_context(const Database& db, DefId root) {
    if (!db.hier.defs[root.index].hot) return {};
    std::vector<DefId> parents;
    for (DefId at = db.def(root).parent; at != kNoDef; at = db.def(at).parent) {
        if (db.hier.defs[at.index].scoped) parents.push_back(at);
    }
    return lookup_context(db, parents);
}

std::size_t WalkContexts::Hash::operator()(const std::vector<DefId>& context) const {
    std::uint64_t hash = 0xcbf29ce484222325;
    for (DefId def : context) hash = (hash ^ def.index) * 0x100000001b3;
    return static_cast<std::size_t>(hash);
}

std::uint32_t WalkContexts::id(std::vector<DefId> context) {
    if (context.empty()) return 0;
    auto found = ids_.find(context);
    if (found != ids_.end()) return found->second;
    const std::uint32_t id = static_cast<std::uint32_t>(list_.size());
    cells_ += context.size();
    list_.push_back(context);
    ids_.emplace(std::move(context), id);
    return id;
}

} // namespace spice::query
