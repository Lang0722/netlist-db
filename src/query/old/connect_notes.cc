// The caveats of answers about `.connect` nets.
#include "query/old/connect_notes.h"

#include "query/old/show.h"

namespace spice::query::old {

namespace {

using std::string;

string statement_places(const Database& db, DefId def,
                        const std::vector<std::uint32_t>& statements) {
    std::vector<string> places;
    for (std::uint32_t k : statements) places.push_back(loc_text(db, db.def(def).connects[k].loc));
    return capped_list(places, kMaxListed);
}

} // namespace

string connect_pins_caveat(const Database& db, const Element& e, const std::vector<PinNet>& pins) {
    std::vector<string> moved;
    for (const PinNet& pin : pins) {
        if (pin.joined_net.empty()) continue;
        moved.push_back(pin.role + " on `" + pin.net + "` is on `" + pin.joined_net + "`");
    }
    if (moved.empty()) return {};
    return "`.connect` joins nodes of " + ticked(db.name(e.name)) +
           " to other nodes, so HSPICE evaluates them as the nodes it keeps: " + join(moved, ", ") +
           " (" + kConnectRule +
           "). `net` is the node as written; `joined_net` is the node that HSPICE keeps, and "
           "`net_info` gives one net for either name";
}

string connect_if_caveat(const Database& db, DefId def, const ConnectedNet& net) {
    std::vector<std::uint32_t> unknown;
    for (std::uint32_t k : net.statements) {
        const ConnectDef& c = db.def(def).connects[k];
        if (c.in_if() && db.if_taken[c.branch] == Taken::Unknown) unknown.push_back(k);
    }
    if (unknown.empty()) return {};
    return "the `.connect` line at " + statement_places(db, def, unknown) +
           " is in a branch of an `.if` block whose condition the query layer cannot evaluate "
           "here (in a subckt, a condition that names a parameter, which each instance "
           "evaluates; or a condition with no value), so the nodes are joined whatever the "
           "condition. HSPICE joins nothing in a branch that it does not take (decks "
           "`connect_if_false`, `connect2_if_false_used`)";
}

} // namespace spice::query::old
