#include "query/params/resolve_param.h"

#include <string>
#include <vector>

#include "query/names.h"
#include "query/other_runs.h"
#include "query/params/path_m.h"
#include "query/params/resolver.h"
#include "query/paths/instance_scope.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// Sets `scopes` to the scopes of the instance path `scope_path` (empty:
// the top level, also in a deck of definitions alone) and `caveats` to
// the caveats of the path.
bool param_scopes(const Database& db, string_view scope_path, std::vector<Scope>& scopes,
                  std::vector<string>& caveats, QueryError& error) {
    InstanceScope scope;
    if (!instance_scope(db, scope_path, ScopeUse::Params, scope, error)) return false;
    caveats = std::move(scope.caveats);
    if (!scope.has_walk) {
        scopes.assign(1, Scope{});
        return true;
    }
    for (string& caveat : param_alter_caveats(db, scope.walk)) caveats.push_back(std::move(caveat));
    scopes = path_scopes(db, scope.walk, LastLine::Instance);
    return true;
}

// The names of the parameters defined on the path of `resolver` that are
// close to `wanted`
std::vector<string> visible_names(const Resolver& resolver, string_view wanted) {
    const Database& db = resolver.db();
    std::vector<SuggestedName> names;
    auto add = [&](string_view name) { names.push_back({name, string(name)}); };
    add("temper");
    for (std::size_t level = 0; level <= resolver.last_level(); ++level) {
        const Scope& scope = resolver.scope(level);
        if (scope.x.is_set()) {
            const Def& holder = db.def(scope.x.holder);
            for (const ParamDef& p : holder.params_of(holder.elements[scope.x.elem])) {
                if (p.name != resolver.m()) add(db.name(p.name));
            }
        }
        const Def& def = db.def(scope.def);
        for (const ParamDef& p : def.params) {
            if (p.alter == 0) add(db.name(p.name));
        }
        for (const ParamDef& p : def.defaults) add(db.name(p.name));
    }
    return suggest_names(wanted, names);
}

bool resolve_param_here(const Database& db, string_view scope_path, string_view name,
                        Resolved& answer, QueryError& error) {
    const string_view wanted = trim_end(trim_start(name));
    if (wanted.empty()) return bad_argument(error, "the parameter name is empty");
    std::vector<Scope> scopes;
    Frame frame; // the caveats of the path, then the node of the value
    if (!param_scopes(db, scope_path, scopes, frame.caveats, error)) return false;
    Resolver resolver(db, std::move(scopes));
    const std::size_t level = resolver.last_level();
    for (string& caveat : path_m_caveats(resolver, level)) {
        frame.caveats.push_back(std::move(caveat));
    }

    string shown = "temper";
    Val value;
    if (equals_ignore_case(wanted, "temper")) {
        value = resolver.temperature();
    } else {
        Sym sym = kNoSym;
        if (!db.names.find(wanted, sym) || resolver.find(level, sym).param == nullptr) {
            return not_found(error, "parameter", wanted, visible_names(resolver, wanted));
        }
        shown = string(db.name(sym));
        value = resolver.resolve(level, sym);
    }
    if (value.node != kNoValueNode) frame.deps.push_back(value.node);
    answer = resolver.answer(std::move(shown), value.value, nullptr, frame);
    return true;
}

} // namespace

bool resolve_param(const Database& db, std::string_view scope_path, std::string_view name,
                   Resolved& answer, QueryError& error) {
    return query_on_big_stack(
        [&] { return resolve_param_here(db, scope_path, name, answer, error); }, error);
}

} // namespace spice::query
