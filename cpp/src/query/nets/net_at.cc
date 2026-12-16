#include "query/nets/net_at.h"

#include "query/connect_notes.h"
#include "query/dspf/lookup.h"
#include "query/dspf/parasitics.h"
#include "query/nets/found_net.h"
#include "query/other_runs.h"
#include "query/paths/caveats.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;

void add(std::vector<string>& caveats, std::vector<string> more) {
    for (string& caveat : more) caveats.push_back(std::move(caveat));
}

// The notes of the pin roles of an answer: its X lines with no port names
struct PinNotes {
    Capped unbound{"`X` line"};  // no visible definition
    Capped mismatch{"`X` line"}; // a node count that is not the port count
};

// The role of the pin `pin` of `def`, whose X lines bind in `scope`. An X
// line with no visible definition, or with a node count that is not the
// port count, has no port names: `n1`, `n2`, ... and a note in `notes`.
string pin_role_in(const Database& db, const Def& def, const BindScope& scope, NetPin pin,
                   PinNotes& notes) {
    const Element& e = def.elements[pin.elem];
    const PinRole role = pin_role(e.kind, pin.pin);
    if (role.kind != PinRole::Kind::Port) return role_name(db, role, nullptr);
    const std::string_view callee = e.callee != kNoSym ? db.name(e.callee) : "";
    const DefId target =
        e.callee != kNoSym ? bind_in(db, scope.def, scope.context, e.callee) : kNoDef;
    if (target == kNoDef) {
        notes.unbound.add(ticked(db.name(e.name)) + " calls subckt " + ticked(callee) +
                          ", which has no visible definition on this path (diagnostic "
                          "`unresolved_subckt`); its pins are listed as n1, n2, …");
        return role_name(db, role, nullptr);
    }
    const Def& ports = db.def(target);
    const std::size_t nodes = def.pins_of(e).size();
    if (ports.ports.size() == nodes) return role_name(db, role, &ports);
    notes.mismatch.add(ticked(db.name(e.name)) + " has " + std::to_string(nodes) +
                       " nodes, but subckt `" + def_name(db, target) + "` has " +
                       std::to_string(ports.ports.size()) +
                       " ports: HSPICE rejects the deck (diagnostic `port_count_mismatch`); its "
                       "pins are listed as n1, n2, …");
    return role_name(db, role, nullptr);
}

// The page `range` of the pins `pins` of `def`, whose X lines bind in
// `scope`, with their nodes in the physical view. The notes of the pin
// roles go to `notes`.
std::vector<Conn> connections(const Database& db, const BindScope& scope, View<NetPin> pins,
                              NetView view, const PageRange& range, PinNotes& notes) {
    const Def& def = db.def(scope.def);
    std::vector<Conn> listed;
    for (std::size_t k = range.first; k < range.last; ++k) {
        const Element& e = def.elements[pins[k].elem];
        Conn conn;
        conn.element = string(db.name(e.name));
        conn.kind = string(kind_name(e.kind, e.letter));
        conn.pin_role = pin_role_in(db, def, scope, pins[k], notes);
        if (e.callee != kNoSym) conn.callee = string(db.name(e.callee));
        if (view == NetView::Physical) conn.node = string(db.name(def.pins_of(e)[pins[k].pin]));
        listed.push_back(std::move(conn));
    }
    return listed;
}

// The caveats of what the net `found` of `def`, shown as `shown`, is:
// ground or a `.global` name, or a port with such a name
std::vector<string> net_caveats(const Database& db, const FoundNet& found, DefId def,
                                const string& shown) {
    std::vector<string> caveats;
    if (found.is_ground) {
        caveats.push_back("ground (`0`, `gnd`, `gnd!`, `ground`) is one net at every level "
                          "(golden `ground_alias`): these are its pins in this scope only");
    } else if (found.is_global) {
        caveats.push_back(ticked(shown) +
                          " is a `.global` net: the same net at every level (golden "
                          "`global_net`); these are its pins in this scope only");
    }
    if (found.is_port && (found.is_global || found.is_ground)) {
        caveats.push_back(ticked(shown) + " is a port of `" + def_name(db, def) +
                          "` and a name that is one net at every level: the answer reads it as "
                          "that net, not as the net that each `X` line connects to the port "
                          "(this conflict was not probed in HSPICE)");
    }
    return caveats;
}

// The caveats of the net `found` of `def` (asked as `asked`, shown as
// `shown`) that come from `.connect`: the net that the statements join,
// and the statements of `.alter` blocks that name its nodes. `sim_dspf`:
// a `.option sim_dspf` file gives the net parasitics.
std::vector<string> connect_caveats(const Database& db, const FoundNet& found, DefId def,
                                    std::string_view asked, const string& shown, bool sim_dspf) {
    std::vector<string> caveats;
    if (db.def(def).connects.empty()) return caveats;
    const DefNets nets(db, def);
    if (found.connected != nullptr) {
        const AskedNet net{asked, found.asked_key, shown, found.key, sim_dspf};
        caveats = connect_net_caveats(db, nets, net, *found.connected);
    }
    add(caveats, connect_alter_caveats(db, nets, found.key, found.asked_key));
    return caveats;
}

// Sets what makes the pin list of `info`, the pins `pins` of `def`, less
// than complete: the elements of types with no reader among them, and the
// lines of `def` that a load error skipped.
void set_incomplete(const Database& db, DefId def, View<NetPin> pins, NetInfo& info) {
    info.incomplete_due_to = unparsed_on(db, def, pins);
    const View<SkippedLine> skipped = skipped_in(db, def);
    info.connectivity_incomplete = !info.incomplete_due_to.empty() || !skipped.empty();
    if (skipped.empty()) return;
    const std::size_t n = skipped.size();
    info.caveats.push_back(std::to_string(n) + " element line" + plural(n, "", "s") +
                           " of this definition " + plural(n, "was", "were") +
                           " skipped by a load error (`diagnostics`): " +
                           plural(n, "its", "their") + " pins are not known, so " +
                           plural(n, "it", "they") + " can touch this net");
    for (const SkippedLine& line : skipped) info.incomplete_due_to.push_back(line.name);
}

} // namespace

NetLookup net_at(const Database& db, std::string_view scope_path, std::string_view net,
                 NetView view, const Page& page, NetAnswer& answer, QueryError& error) {
    const std::string_view asked = trim_end(trim_start(net));
    if (asked.empty()) {
        bad_argument(error, "the net name is empty");
        return NetLookup::Failed;
    }
    answer = NetAnswer{};
    Chain& chain = answer.chain;
    if (!net_chain(db, scope_path, chain, error)) return NetLookup::Failed;
    const NetScope& here = chain.end();
    const DefId def = here.def();
    FoundNet found;
    if (!find_net(db, def, asked, found)) {
        no_such_net(db, def, asked, error);
        return NetLookup::NoSuchNet;
    }

    NetInfo& info = answer.info;
    answer.key = found.key;
    info.scope = here.path;
    info.def = def_name(db, def);
    info.net = shown_name(db, found, def, asked);
    info.is_port = found.is_port;
    info.is_global = found.is_global;
    info.is_ground = found.is_ground;
    info.total = found.pins.size();
    info.has_parasitics =
        dspf::net_parasitics(db, here.path, def, found.key, info.parasitics) ||
        dspf::parasitics_above(db, chain.levels, found.key, info.parasitics);
    info.caveats = chain.caveats;
    add(info.caveats, net_caveats(db, found, def, info.net));
    add(info.caveats, connect_caveats(db, found, def, asked, info.net, info.has_parasitics));
    set_incomplete(db, def, found.pins, info);

    PageRange range;
    if (!page_range(found.pins.size(), page, range, error)) return NetLookup::Failed;
    PinNotes notes;
    info.connections = paged<Conn>(range, page);
    info.connections.items = connections(db, here.scope, found.pins, view, range, notes);
    notes.unbound.add_to(info.caveats);
    notes.mismatch.add_to(info.caveats);
    return NetLookup::Found;
}

} // namespace spice::query
