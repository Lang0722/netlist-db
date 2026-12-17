#include "query/old/params/path_m.h"

#include "query/old/params/reasons.h"
#include "query/old/rejects.h"
#include "query/old/show.h"

namespace spice::query::old {

namespace {

// The `m` of the element line `e` of `def`: the last one wins. Null when
// the line has none.
const ParamDef* multiplier(const Def& def, const Element& e, Sym m) {
    const View<ParamDef> params = def.params_of(e);
    for (std::size_t k = params.size(); k-- > 0;) {
        if (params[k].name == m) return &params[k];
    }
    return nullptr;
}

} // namespace

std::vector<std::string> path_m_caveats(Resolver& resolver, std::size_t upto) {
    std::vector<std::string> caveats;
    const Database& db = resolver.db();
    const Sym m = resolver.m();
    if (m == kNoSym) return caveats;
    for (std::size_t level = 1; level <= upto; ++level) {
        const Scope& scope = resolver.scope(level);
        if (!scope.x.is_set()) continue;
        const Def& holder = db.def(scope.x.holder);
        const Element& e = holder.elements[scope.x.elem];
        const ParamDef* written = multiplier(holder, e, m);
        std::string number; // (a number as written: `path_caveats` has it)
        if (written == nullptr || written->has_num ||
            m_not_positive(db, e, holder.params_of(e), m, number)) {
            continue;
        }
        const Evaluated value =
            resolver.eval_param(*written, level - 1, Statistical::Rejected, Text::body());
        if (value.value.ok && value.value.number <= 0.0) {
            caveats.push_back(reasons::m_not_positive(scope.path, param_shown(db, *written),
                                                      value.value.number));
        }
    }
    return caveats;
}

} // namespace spice::query::old
