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

// A pin of the physical view: of an element of the model, or of a
// parasitic line (its index in `FoundNet::parasitic`)
struct MergedPin {
    bool is_parasitic = false;
    NetPin device;
    std::size_t parasitic = 0;
};

// The device pins `pins` and the parasitic pins `parasitic` of `def` in
// the order of the lines (the order of its elements before the load left
// the parasitic lines out)
std::vector<MergedPin> merged_pins(const Database& db, DefId def, View<NetPin> pins,
                                   const std::vector<dspf::ParasiticPin>& parasitic) {
    const Def& d = db.def(def);
    const dspf::IncludedDspf* dspf = dspf::included_dspf(db, def);
    // the line of each element in the DSPF (an element of another file
    // takes the line of the one before it)
    std::vector<std::uint32_t> line_of;
    line_of.reserve(d.elements.size());
    std::uint32_t last = 0;
    for (const Element& e : d.elements) {
        if (dspf != nullptr && e.loc.file == dspf->file) last = e.loc.line;
        line_of.push_back(last);
    }
    std::vector<MergedPin> merged;
    merged.reserve(pins.size() + parasitic.size());
    std::size_t device = 0;
    for (std::size_t k = 0; k < parasitic.size(); ++k) {
        for (; device < pins.size() && line_of[pins[device].elem] <= parasitic[k].line; ++device) {
            merged.push_back({false, pins[device], 0});
        }
        merged.push_back({true, NetPin{}, k});
    }
    for (; device < pins.size(); ++device) merged.push_back({false, pins[device], 0});
    return merged;
}

// The pin `pin` of `def`, whose X lines bind in `scope`, as an answer
// lists it; with its node in the physical view
Conn device_conn(const Database& db, const BindScope& scope, NetPin pin, NetView view,
                 PinNotes& notes) {
    const Def& def = db.def(scope.def);
    const Element& e = def.elements[pin.elem];
    Conn conn;
    conn.element = string(db.name(e.name));
    conn.kind = string(kind_name(e.kind, e.letter));
    conn.pin_role = pin_role_in(db, def, scope, pin, notes);
    if (e.callee != kNoSym) conn.callee = string(db.name(e.callee));
    if (view == NetView::Physical) conn.node = string(db.name(def.pins_of(e)[pin.pin]));
    return conn;
}

// The pin `pin` of a parasitic line, as an answer lists it
Conn parasitic_conn(const dspf::ParasiticPin& pin) {
    Conn conn;
    conn.element = pin.element;
    conn.kind = string(kind_name(pin.kind, '\0'));
    conn.pin_role = std::to_string(pin.pin + 1);
    conn.node = pin.node;
    return conn;
}

// Sets `listed` to the page `page` of the pins of the net `found` of the
// definition of `scope`, whose X lines bind in `scope`: the device pins,
// and in the physical view the parasitic pins among them, in the order of
// the lines. The notes of the pin roles go to `notes`.
bool connections(const Database& db, const BindScope& scope, const FoundNet& found, NetView view,
                 const Page& page, PinNotes& notes, Paged<Conn>& listed, QueryError& error) {
    const View<NetPin> pins = found.pins.view();
    PageRange range;
    if (!page_range(pins.size() + found.parasitic.size(), page, range, error)) return false;
    listed = paged<Conn>(range, page);
    if (found.parasitic.empty()) {
        for (std::size_t k = range.first; k < range.last; ++k) {
            listed.items.push_back(device_conn(db, scope, pins[k], view, notes));
        }
        return true;
    }
    const std::vector<MergedPin> merged = merged_pins(db, scope.def, pins, found.parasitic);
    for (std::size_t k = range.first; k < range.last; ++k) {
        const MergedPin& pin = merged[k];
        listed.items.push_back(pin.is_parasitic
                                   ? parasitic_conn(found.parasitic[pin.parasitic])
                                   : device_conn(db, scope, pin.device, view, notes));
    }
    return true;
}

// The caveats of what the net `found` of `def` (asked as `asked`, shown
// as `shown`) is: ground or a `.global` name, a node of parasitics only,
// a port with such a name, a node of a DSPF net
std::vector<string> net_caveats(const Database& db, const FoundNet& found, DefId def,
                                std::string_view asked, const string& shown, NetView view) {
    std::vector<string> caveats;
    if (found.is_ground) {
        caveats.push_back("ground (`0`, `gnd`, `gnd!`, `ground`) is one net at every level "
                          "(golden `ground_alias`): these are its pins in this scope only");
    } else if (found.is_global) {
        caveats.push_back(ticked(shown) +
                          " is a `.global` net: the same net at every level (golden "
                          "`global_net`); these are its pins in this scope only");
    }
    if (found.only_parasitic) {
        caveats.push_back("only parasitic R and C of a DSPF touch " + ticked(shown) +
                          ": the logical view lists no pin; the physical view lists them");
    }
    if (found.is_port && (found.is_global || found.is_ground)) {
        caveats.push_back(ticked(shown) + " is a port of `" + def_name(db, def) +
                          "` and a name that is one net at every level: the answer reads it as "
                          "that net, not as the net that each `X` line connects to the port "
                          "(this conflict was not probed in HSPICE)");
    }
    const dspf::LogicalNet& net = found.net;
    if (net.dspf != nullptr && view == NetView::Logical && net.key != found.asked_key) {
        caveats.push_back(ticked(asked) + " is a node of the DSPF net " + ticked(shown) +
                          " (its `*|NET` block in " + ticked(net.dspf->blocks.file) +
                          "): the answer is for that net; the physical view lists the pins of "
                          "the node itself");
    }
    return caveats;
}

// The caveats of the net `found` of `def` (asked as `asked`, shown as
// `shown`) that come from `.connect`: its joined nets, the DSPF blocks
// that they join, and the statements of `.alter` blocks that name its
// nodes. `sim_dspf`: a `.option sim_dspf` file gives the net parasitics.
std::vector<string> connect_caveats(const Database& db, const FoundNet& found, DefId def,
                                    std::string_view asked, const string& shown, bool sim_dspf) {
    std::vector<string> caveats;
    if (db.def(def).connects.empty()) return caveats;
    const DefNets nets(db, def);
    AskedNet net;
    net.asked = asked;
    net.asked_key = found.asked_key;
    net.shown = shown;
    net.key = found.net.key;
    net.in_block = found.net.dspf != nullptr;
    net.dspf = sim_dspf || dspf::included_dspf(db, def) != nullptr;
    for (const ConnectedNet* joined : found.connected) {
        add(caveats, connect_net_caveats(db, nets, net, *joined));
    }
    string blocks = dspf::joined_blocks_caveat(found.net);
    if (!blocks.empty()) caveats.push_back(std::move(blocks));
    add(caveats, connect_alter_caveats(db, nets, found.net.key, found.asked_key));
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
    const string local = chain.local(asked);
    const NetScope& here = chain.end();
    const DefId def = here.def();
    FoundNet found;
    // (an error of a read of a DSPF is given as "no such net" too: the
    // name is then tried as a full node name)
    if (!find_net(db, def, local, view, found, error)) return NetLookup::NoSuchNet;

    NetInfo& info = answer.info;
    const std::uint32_t key = found.net.key;
    const View<NetPin> pins = found.pins.view();
    answer.key = key;
    info.scope = here.path;
    info.def = def_name(db, def);
    info.net = shown_name(db, found, def, local);
    info.is_port = found.is_port;
    info.is_global = found.is_global;
    info.is_ground = found.is_ground;
    info.total = pins.size() + found.parasitic.size();
    info.has_parasitics = dspf::net_parasitics(db, here.path, def, key, info.parasitics) ||
                          dspf::parasitics_above(db, chain.levels, key, info.parasitics);
    info.caveats = chain.caveats;
    add(info.caveats, net_caveats(db, found, def, local, info.net, view));
    add(info.caveats, connect_caveats(db, found, def, local, info.net, info.has_parasitics));
    set_incomplete(db, def, pins, info);

    PinNotes notes;
    if (!connections(db, here.scope, found, view, page, notes, info.connections, error)) {
        return NetLookup::Failed;
    }
    notes.unbound.add_to(info.caveats);
    notes.mismatch.add_to(info.caveats);
    return NetLookup::Found;
}

} // namespace spice::query
