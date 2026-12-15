#include "query/other_runs.h"

#include "query/show.h"

namespace spice::query {

std::vector<std::string> def_alter_caveats(const Database& db, DefId def) {
    std::vector<std::string> caveats;
    if (db.alters.empty() || def == kRoot) return caveats;
    const Def& d = db.def(def);
    DefId parent = d.parent == kNoDef ? kRoot : d.parent;
    for (DefId other : db.def(parent).nested) {
        const Def& o = db.def(other);
        if (o.name != d.name || o.alter == 0) continue;
        caveats.push_back("subckt `" + def_name(db, def) + "` is defined again by .alter #" +
                          std::to_string(o.alter) + " at " + loc_text(db, o.loc) +
                          ": this answer describes the first run");
    }
    return caveats;
}

} // namespace spice::query
