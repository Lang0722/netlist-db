#include "query/paths/instance_scope.h"

#include "query/model.h"
#include "query/paths/caveats.h"
#include "query/paths/flat.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

// Sets `scope` to the scope `asked`, which names no instance, as a level
// that an included DSPF flattens: for the nets, the instance that holds
// its names; for the parameters, an error that says why. Returns false
// with `error` as it is when `asked` is no such level.
bool flattened_scope(const Database& db, std::string_view asked, ScopeUse used,
                     InstanceScope& scope, QueryError& error) {
    FlatScope flat;
    if (!flat_scope(db, asked, flat)) return false;
    if (used == ScopeUse::Params) {
        const std::string at = instance_at(flat.walk.path);
        return bad_argument(error, ticked(ascii_lower(asked)) + " is no instance: " +
                                       flat.source() +
                                       ", so this level has no parameter scope of its own: its "
                                       "devices are elements of " +
                                       at + " whose names hold the path `" + flat.prefix +
                                       "…` (resolve_element reads them), and the parameters "
                                       "there are those of " +
                                       at);
    }
    scope.has_walk = true;
    scope.caveats = {flat.caveat(asked)};
    for (std::string& caveat : path_caveats(db, flat.walk)) {
        scope.caveats.push_back(std::move(caveat));
    }
    scope.flat_prefix = std::move(flat.prefix);
    scope.walk = std::move(flat.walk);
    return true;
}

} // namespace

bool instance_scope(const Database& db, std::string_view path, ScopeUse used,
                    InstanceScope& scope, QueryError& error) {
    scope = InstanceScope{};
    const std::string_view asked = trim_end(trim_start(path));
    if ((asked.empty() || asked == ".") && db.root.kind == Root::Kind::None) return true;

    Walk& walked = scope.walk;
    if (!walk(db, asked, Want::Instance, walked, error)) {
        return flattened_scope(db, asked, used, scope, error);
    }
    const ElemAt at = walked.element();
    if (at.is_set()) {
        const Element& e = db.element(at);
        if (e.kind != ElemKind::Instance) {
            const char* instead = used == ScopeUse::Params ? "resolve_element for its parameters"
                                                           : "element_info for its nets";
            return bad_argument(error, ticked(walked.path) + " is a " +
                                           std::string(kind_name(e.kind, e.letter)) +
                                           ", not a subckt instance: give the path of the "
                                           "instance that holds it (or use " +
                                           instead + ")");
        }
        if (walked.binding() == kNoDef) {
            const char* lacks = used == ScopeUse::Params ? "scope" : "nets";
            const std::string_view callee = e.callee != kNoSym ? db.name(e.callee) : "";
            return bad_argument(error, ticked(walked.path) + " calls subckt " + ticked(callee) +
                                           ", which has no visible definition on this path "
                                           "(diagnostic `unresolved_subckt`): it has no " +
                                           lacks);
        }
    }
    scope.has_walk = true;
    scope.caveats = std::move(walked.caveats);
    walked.caveats.clear();
    for (std::string& caveat : path_caveats(db, walked)) scope.caveats.push_back(std::move(caveat));
    return true;
}

} // namespace spice::query
