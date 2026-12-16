#include "query/other_runs.h"

#include <algorithm>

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

std::vector<std::string> elem_alter_caveats(const Database& db, DefId holder, Sym name) {
    std::vector<std::string> caveats;
    if (db.alters.empty()) return caveats;
    for (const Element& other : db.def(holder).elements) {
        if (other.name != name || other.alter == 0) continue;
        caveats.push_back("`" + std::string(db.name(name)) + "` is changed by .alter #" +
                          std::to_string(other.alter) + " at " + loc_text(db, other.loc) +
                          ": this answer describes the first run (golden `alter`: the changes "
                          "of the `.alter` blocks accumulate over the runs)");
    }
    return caveats;
}

std::vector<std::string> swept_caveats(const Database& db, Sym name) {
    std::vector<std::string> caveats;
    // `swept` is sorted by name
    auto first = std::lower_bound(db.swept.begin(), db.swept.end(), name,
                                  [](const Swept& swept, Sym wanted) { return swept.name < wanted; });
    for (auto swept = first; swept != db.swept.end() && swept->name == name; ++swept) {
        std::string via;
        if (swept->has_data) {
            via = " (a parameter of the `.data` block `" + std::string(db.name(swept->data_name)) +
                  "` at " + loc_text(db, swept->data_loc) + ")";
        }
        caveats.push_back("`" + std::string(db.name(name)) + "` is swept by ." + swept->command +
                          " at " + loc_text(db, swept->loc) + via +
                          "; this is the nominal value, the one of the deck, which is the `.op` "
                          "value");
    }
    return caveats;
}

std::vector<std::string> temp_alter_caveats(const Database& db) {
    std::vector<std::string> caveats;
    for (const ParamDef& temp : db.temps) {
        if (temp.alter == 0) continue;
        caveats.push_back("the temperature is set again by .alter #" + std::to_string(temp.alter) +
                          " at " + loc_text(db, temp.loc) +
                          ": this is the first run's temperature");
    }
    return caveats;
}

} // namespace spice::query
