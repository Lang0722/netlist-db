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

std::vector<std::string> path_alter_caveats(const Database& db, const Walk& walked) {
    std::vector<std::string> caveats;
    auto add = [&](std::vector<std::string> more) {
        for (std::string& caveat : more) caveats.push_back(std::move(caveat));
    };
    for (DefId def : walked.instance_defs()) add(def_alter_caveats(db, def));
    for (const Walk::Line& line : walked.lines()) {
        const Sym name = db.def(line.at.holder).elements[line.at.elem].name;
        add(elem_alter_caveats(db, line.at.holder, name));
    }
    return caveats;
}

std::vector<std::string> param_alter_caveats(const Database& db, const Walk& walked) {
    std::vector<std::string> caveats;
    if (db.alters.empty()) return caveats;
    Sym parhier = kNoSym;
    db.names.find("parhier", parhier);
    for (const ParamDef& option : db.options) {
        if (option.name != parhier || option.alter == 0) continue;
        caveats.push_back("`.option parhier` is set again by .alter #" +
                          std::to_string(option.alter) + " at " + loc_text(db, option.loc) +
                          ": this answer uses the first run's parhier (" +
                          (db.parhier == Parhier::Local ? "local" : "global") +
                          "), and a later run can take other definitions (golden `alter`: the "
                          "changes of the `.alter` blocks accumulate over the runs)");
    }
    for (std::string& caveat : path_alter_caveats(db, walked)) {
        caveats.push_back(std::move(caveat));
    }
    return caveats;
}

std::vector<std::string> connect_alter_caveats(const Database& db, const DefNets& nets,
                                               std::uint32_t key, std::uint32_t asked) {
    std::vector<std::string> caveats;
    auto on_net = [&](Sym node) {
        const std::uint32_t own = net_key(db, node);
        return own == asked || nets.joined(own) == key;
    };
    for (const ConnectDef& c : db.def(nets.def()).connects) {
        if (c.alter == 0 || !(on_net(c.node1) || on_net(c.node2))) continue;
        caveats.push_back("`.connect " + std::string(db.name(c.node1)) + " " +
                          std::string(db.name(c.node2)) + "` of .alter #" +
                          std::to_string(c.alter) + " at " + loc_text(db, c.loc) +
                          " joins these nodes in the later runs: this answer describes the first "
                          "run");
    }
    return caveats;
}

std::vector<std::string> swept_caveats(const Database& db, Sym name) {
    std::vector<std::string> caveats;
    // `swept` is sorted by name
    auto before = [](const Swept& swept, Sym wanted) { return swept.name < wanted; };
    auto first = std::lower_bound(db.swept.begin(), db.swept.end(), name, before);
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

std::vector<std::string> option_alter_caveats(const Database& db, std::string_view name) {
    std::vector<std::string> caveats;
    Sym sym = kNoSym;
    if (!db.names.find(name, sym)) return caveats;
    for (const ParamDef& option : db.options) {
        if (option.name != sym || option.alter == 0) continue;
        caveats.push_back("`.option " + std::string(name) + "` is set again by .alter #" +
                          std::to_string(option.alter) + " at " + loc_text(db, option.loc) +
                          ": this is the first run's value");
    }
    return caveats;
}

} // namespace spice::query
