#include "query/connect_notes.h"

#include <algorithm>

#include "query/show.h"

namespace spice::query {

namespace {

using std::string;

// The places of the statements `statements` of `def`, listed
string statement_places(const Database& db, DefId def,
                        const std::vector<std::uint32_t>& statements) {
    std::vector<string> places;
    for (std::uint32_t k : statements) places.push_back(loc_text(db, db.def(def).connects[k].loc));
    return capped_list(places, kMaxListed);
}

// The names of `nodes`, each between ticks
std::vector<string> ticked_names(const Database& db, const std::vector<Sym>& nodes) {
    std::vector<string> names;
    for (Sym node : nodes) names.push_back(ticked(db.name(node)));
    return names;
}

// The caveat of the joined net `joined` of the answer `asked`, whose
// statements are at `places`: its nodes, and what makes it ground or a
// `.global` net, the `.global` names that it replaces in its definition,
// or the ports that it joins.
string joined_net_caveat(const Database& db, const DefNets& nets, const AskedNet& asked,
                         const ConnectedNet& joined, const string& places) {
    const DefId def = nets.def();
    const string shown = ticked(asked.shown);
    string text = "net " + shown + " joins " + std::to_string(joined.nodes.size()) +
                  " nodes by `.connect` (" + places +
                  "): " + capped_list(ticked_names(db, joined.nodes), kMaxListed) +
                  ". HSPICE evaluates them as one node (" + kConnectRule +
                  "), so the pins of all of them are listed";
    if (asked.key == kGroundKey) {
        text += ". A name of ground makes the joined net ground (deck `connect_ground_first`)";
        if (joined.ground_lost) {
            text += ", but ground is not the first node of the first statement of this net, so "
                    "HSPICE replaces ground and rejects the deck (diagnostic `connect_ground`)";
        }
    } else if (nets.is_global(asked.key)) {
        text += ". The kept name " + shown +
                " is a `.global` name, so the joined net is that `.global` net (deck "
                "`connect3_global_first`)";
    }
    // in a subckt, a `.global` name that the net replaces (at the top
    // level the `.global` net is the net of the top level)
    std::vector<Sym> replaced;
    for (Sym node : joined.nodes) {
        const std::uint32_t key = net_key(db, node);
        if (def != kRoot && key != asked.key && is_global_key(db, key)) replaced.push_back(node);
    }
    if (!replaced.empty() && asked.key != kGroundKey) {
        text += ". The `.global` name " + capped_list(ticked_names(db, replaced), kMaxListed) +
                " is this net in `" + def_name(db, def) +
                "` only: the `.global` net of the other levels does not change (decks "
                "`connect2_global_used`, `connect2_two_globals_used`)";
    }
    const std::vector<Sym>& ports = db.def(def).ports;
    const auto joined_ports = std::count_if(joined.nodes.begin(), joined.nodes.end(), [&](Sym n) {
        return std::find(ports.begin(), ports.end(), n) != ports.end();
    });
    if (joined_ports > 1) {
        text += ". It joins " + std::to_string(joined_ports) + " ports of `" + def_name(db, def) +
                "`, and HSPICE rejects such a definition (diagnostic `connect_ports`)";
    }
    return text;
}

} // namespace

std::vector<string> connect_net_caveats(const Database& db, const DefNets& nets,
                                        const AskedNet& asked, const ConnectedNet& joined) {
    std::vector<string> caveats;
    const string places = statement_places(db, nets.def(), joined.statements);
    if (!asked.in_block && asked.asked_key != asked.key) {
        const string kept = asked.key == kGroundKey ? "ground" : ticked(asked.shown);
        caveats.push_back(ticked(asked.asked) + " is joined to " + kept + " by `.connect` (" +
                          places + "): HSPICE evaluates the joined nodes as one node, " + kept +
                          " (" + kConnectRule + "). This answer is for that net");
    }
    caveats.push_back(joined_net_caveat(db, nets, asked, joined, places));
    string in_if = connect_if_caveat(db, nets.def(), joined);
    if (!in_if.empty()) caveats.push_back(std::move(in_if));
    if (asked.dspf) {
        caveats.push_back("`" + def_name(db, nets.def()) +
                          "` has a DSPF and `.connect` joins nodes of this net: the answer reads "
                          "the DSPF nets first and then joins the `.connect` nodes (deck "
                          "`connect_dspf`)");
    }
    return caveats;
}

string connect_trace_note(const Database& db, const ConnectedNet& joined, std::string_view name,
                          std::string_view path) {
    std::vector<string> nodes;
    for (Sym node : joined.nodes) nodes.emplace_back(db.name(node));
    return ticked(name) + " in " + ticked(path) + " joins the nodes " +
           capped_list(nodes, kMaxListed) +
           " by `.connect`: HSPICE evaluates them as one node (" + kConnectRule +
           "), so the trace goes on from all of them";
}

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

} // namespace spice::query
