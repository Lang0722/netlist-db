// The answer of `net_info`: a net found by its name, or its full node name,
// with its pins, flags, parasitics and caveats.
#include "query/net_info.h"

#include <algorithm>
#include <utility>

#include "query/element.h"
#include "query/net_parasitics.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// X lines whose pins have no port names
struct PinNotes {
    Capped unbound{"`X` line"};  // no visible definition
    Capped mismatch{"`X` line"}; // a node count that is not the port count
};

Conn device_conn(const InstanceView& view, LinePin pin, NetView in_view, PinNotes& notes) {
    const ElementLine& line = *view.nets().elements()[pin.element];
    const std::vector<string_view> nodes = view.nodes(pin.element);
    Conn conn;
    conn.element = string(line.name());
    conn.kind = kind_name(line.kind(), line.name());
    const SubcktDef* bound = nullptr;
    if (line.kind() == RecordKind::SubcktCall) {
        conn.callee = string(line.text(line.subckt_call().subckt));
        bound = binding(view.instance().path, line);
        const string listed = "; its pins are listed as n1, n2, …";
        SelectError why;
        if (bound == nullptr) {
            why.kind = SelectError::Kind::NoSubckt;
            notes.unbound.add(no_instance(ticked(line.name()), conn.callee, why) + listed);
        } else if (bound->def->ports.size() != nodes.size()) {
            why.kind = SelectError::Kind::NodeCount;
            why.count = nodes.size();
            why.ports = bound->def->ports.size();
            notes.mismatch.add(no_instance(ticked(line.name()), def_name(bound), why) + listed);
        }
    }
    conn.pin_role = pin_role(line, pin.pin, nodes.size(), bound);
    if (in_view == NetView::Physical) conn.node = string(nodes[pin.pin]);
    return conn;
}

Conn parasitic_conn(const ParasiticPin& pin) {
    const dspf::RcWords words = pin.lines->words(*pin.line);
    Conn conn;
    conn.element = string(words.name);
    conn.kind = pin.line->letter == dspf::RcLetter::R ? "resistor" : "capacitor";
    conn.pin_role = std::to_string(pin.pin + 1);
    conn.node = string(words.nodes[pin.pin]);
    return conn;
}

// A pin of the physical view: of an element, or of a parasitic line
struct MergedPin {
    bool is_parasitic = false;
    std::size_t index = 0; // in the pins or in the parasitic pins
};

// In line order, as before the load left the parasitic lines out: each
// element takes the line of the last element of the DSPF at or before it
std::vector<MergedPin> merged_pins(const Session& session, const InstanceView& view,
                                   const FoundNet& found) {
    const SourceFile* dspf = view.dspf()->file().file;
    const std::vector<const ElementLine*>& elements = view.nets().elements();
    std::vector<std::uint32_t> line_of;
    line_of.reserve(elements.size());
    std::uint32_t last = 0;
    for (const ElementLine* line : elements) {
        if (line->file == dspf) last = session.loc(dspf, line->name_span().line).line;
        line_of.push_back(last);
    }
    std::vector<MergedPin> merged;
    merged.reserve(found.pins.size() + found.parasitic.size());
    std::size_t device = 0;
    for (std::size_t k = 0; k < found.parasitic.size(); ++k) {
        for (; device < found.pins.size() &&
               line_of[found.pins[device].element] <= found.parasitic[k].line->line;
             ++device) {
            merged.push_back({false, device});
        }
        merged.push_back({true, k});
    }
    for (; device < found.pins.size(); ++device) merged.push_back({false, device});
    return merged;
}

// The device pins, and in the physical view the parasitic pins among them,
// in line order
bool connections(const Session& session, const InstanceView& view, const FoundNet& found,
                 NetView in_view, const Page& page, PinNotes& notes, Paged<Conn>& listed,
                 QueryError& error) {
    PageRange range;
    if (!page_range(found.pins.size() + found.parasitic.size(), page, range, error)) return false;
    listed = paged<Conn>(range, page);
    if (found.parasitic.empty()) {
        for (std::size_t k = range.first; k < range.last; ++k) {
            listed.items.push_back(device_conn(view, found.pins[k], in_view, notes));
        }
        return true;
    }
    const std::vector<MergedPin> merged = merged_pins(session, view, found);
    for (std::size_t k = range.first; k < range.last; ++k) {
        const MergedPin& pin = merged[k];
        listed.items.push_back(pin.is_parasitic
                                   ? parasitic_conn(found.parasitic[pin.index])
                                   : device_conn(view, found.pins[pin.index], in_view, notes));
    }
    return true;
}

std::vector<string> net_caveats(const InstanceView& view, const FoundNet& found,
                                string_view asked, const string& shown, NetView in_view) {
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
    const bool is_port = !found.ports.empty();
    if (is_port && (found.is_global || found.is_ground)) {
        caveats.push_back(ticked(shown) + " is a port of " +
                          ticked(def_name(view.instance().def)) +
                          ", which is the root here: no `X` line connects the port, so the answer "
                          "reads its name as the net of every level. In an instance the name is "
                          "the net that the `X` line connects to the port");
    } else if (is_port && found.key == "0") {
        caveats.push_back("a name of ground is on a port of " +
                          ticked(def_name(view.instance().def)) +
                          ": in this instance `0`, `gnd`, `gnd!` and `ground` are the net that "
                          "the `X` line connects to the port, not ground (decks `nr_port_gnd`, "
                          "`nr_sub_ground_port` of `scripts/hspice_kit/net_rules`)");
    }
    if (found.net.dspf == nullptr && node_key(found.net.name) != found.key) {
        caveats.push_back("a `.connect` of the top level joins the `.global` name " +
                          ticked(found.net.name) + " to " + ticked(shown) +
                          ", at every level (decks `nr_top_two_globals`, `nr_top_ground_global` "
                          "of `scripts/hspice_kit/net_rules`)");
    }
    const dspf::LogicalNet& net = found.net;
    if (net.dspf != nullptr && in_view == NetView::Logical && found.key != found.asked_key) {
        caveats.push_back(ticked(asked) + " is a node of the DSPF net " + ticked(shown) +
                          " (its `*|NET` block in " + ticked(net.dspf->file().file->path) +
                          "): the answer is for that net; the physical view lists the pins of "
                          "the node itself");
    }
    return caveats;
}

// Its nodes, what makes it ground or a `.global` net, the `.global` names it
// replaces in a subckt, and the ports it joins
string joined_net_caveat(const InstanceView& view, const FoundNet& found, const string& shown,
                         const ConnectedNet& joined, const string& places) {
    const SubcktDef* def = view.instance().def;
    std::vector<string> nodes;
    for (string_view node : joined.nodes) nodes.push_back(ticked(node));
    string text = "net " + ticked(shown) + " joins " + std::to_string(joined.nodes.size()) +
                  " nodes by `.connect` (" + places + "): " + capped_list(nodes, kMaxListed) +
                  ". HSPICE evaluates them as one node (" + kConnectRule +
                  "), so the pins of all of them are listed";
    if (found.is_ground) {
        text += ". A name of ground makes the joined net ground (deck `connect_ground_first`)";
        if (joined.ground_replaced) {
            text += ", but ground is not the first node of the first statement of this net, so "
                    "HSPICE replaces ground and rejects the deck (diagnostic `connect_ground`)";
        }
    } else if (found.is_global) {
        text += ". The kept name " + ticked(shown) +
                " is a `.global` name, so the joined net is that `.global` net (deck "
                "`connect3_global_first`)";
    }
    // The `.global` names that are another net at the other levels. A top-level
    // join of a `.global` name to another one, or to ground, is for every level.
    const bool every_level = def == nullptr && (found.is_global || found.is_ground);
    std::vector<string> replaced;
    for (string_view node : joined.nodes) {
        const string key = node_key(node);
        const bool same = key == found.key && found.is_global;
        if (!every_level && !same && view.nets().globals().net_of.count(key) != 0) {
            replaced.push_back(ticked(node));
        }
    }
    if (!replaced.empty() && !found.is_ground) {
        text += ". The `.global` name " + capped_list(replaced, kMaxListed) + " is this net " +
                (def == nullptr ? string("at the top level") : "in " + ticked(def_name(def))) +
                " only: the `.global` net of the other levels does not change (decks " +
                (def == nullptr ? "`nr_top_local_global`, `nr_top_chain_globals`"
                                : "`connect2_global_used`, `connect2_two_globals_used`") +
                ")";
    }
    std::size_t ports = 0;
    for (string_view port : view.nets().ports()) {
        for (string_view node : joined.nodes) {
            if (node_key(node) == node_key(port)) ++ports;
        }
    }
    if (ports > 1) {
        text += ". It joins " + std::to_string(ports) + " ports of " + ticked(def_name(def)) +
                ", and HSPICE rejects such a definition (diagnostic `connect_ports`)";
    }
    return text;
}

bool has_connects(const Session& session, const NetInstance& at) {
    const PathLevel& level = at.path.back();
    if (!connects_of(level).empty()) {
        return true;
    }
    if (at.def != nullptr) return false;
    for (const Level& run : session.netlist().alters) {
        if (!run.connects.empty()) return true;
    }
    return false;
}

std::vector<string> connect_caveats(const Session& session, const InstanceView& view,
                                    const FoundNet& found, string_view asked, const string& shown,
                                    bool has_parasitics) {
    std::vector<string> caveats;
    if (!has_connects(session, view.instance())) return caveats;
    const bool in_block = found.net.dspf != nullptr;
    const bool with_dspf = has_parasitics || view.dspf() != nullptr;
    for (const string& net : found.net.connected) {
        ConnectedNet joined;
        if (!connected_net(view, net, joined)) continue;
        const string places = statement_places(session, joined.statements);
        if (!in_block && found.asked_key != found.key) {
            const string kept = found.is_ground ? "ground" : ticked(shown);
            caveats.push_back(ticked(asked) + " is joined to " + kept + " by `.connect` (" +
                              places + "): HSPICE evaluates the joined nodes as one node, " +
                              kept + " (" + kConnectRule + "). This answer is for that net");
        }
        caveats.push_back(joined_net_caveat(view, found, shown, joined, places));
        if (with_dspf) {
            caveats.push_back(ticked(def_name(view.instance().def)) +
                              " has a DSPF and `.connect` joins nodes of this net: the answer "
                              "reads the DSPF nets first and then joins the `.connect` nodes "
                              "(deck `connect_dspf`)");
        }
    }
    string blocks = joined_blocks_caveat(found.net);
    if (!blocks.empty()) caveats.push_back(std::move(blocks));
    append(caveats, connect_alter_caveats(session, view, found.key, found.asked_key));
    return caveats;
}

// Elements with no reader among the pins, and lines a load error skipped
void set_incomplete(const Session& session, const InstanceView& view, const FoundNet& found,
                    NetInfo& info) {
    info.incomplete_due_to = unread_on(view, found.pins);
    const std::vector<string> skipped = skipped_in(session, view.instance().def);
    info.connectivity_incomplete = !info.incomplete_due_to.empty() || !skipped.empty();
    if (skipped.empty()) return;
    info.caveats.push_back(skipped_caveat(skipped.size()));
    for (const string& name : skipped) info.incomplete_due_to.push_back(name);
}

enum class NetLookup : std::uint8_t {
    Found,
    NoSuchNet, // the scope has no net of that name: the error gives the close names
    Failed,    // any other error: the scope path, the net name, the page
};

NetLookup net_at(NetQuestion& question, string_view scope_path, string_view asked, NetView view,
                 const Page& page, NetAnswer& answer, QueryError& error) {
    if (asked.empty()) {
        bad_argument(error, "the net name is empty");
        return NetLookup::Failed;
    }
    answer = NetAnswer{};
    NetChain& chain = answer.chain;
    if (!net_chain(question, scope_path, chain, error)) return NetLookup::Failed;
    const Session& session = question.session();
    const string local = chain.flat_prefix + string(asked);
    const NetInstance& here = chain.end();
    const InstanceView in_scope(question, here);
    FoundNet found;
    // (a DSPF read error is "no such net" too: the name is then tried as a
    // full node name)
    if (!find_net(question, in_scope, local, view, true, found, error)) return NetLookup::NoSuchNet;

    NetInfo& info = answer.info;
    answer.key = found.key;
    info.scope = here.name;
    info.def = def_name(here.def);
    info.net = shown_name(in_scope, found, local);
    info.is_port = !found.ports.empty();
    info.is_global = found.is_global;
    info.is_ground = found.is_ground;
    info.total = found.pins.size() + found.parasitic.size();
    info.has_parasitics = net_parasitics(question, chain, in_scope, found, info.parasitics);
    info.caveats = chain.caveats;
    append(info.caveats, net_caveats(in_scope, found, local, info.net, view));
    append(info.caveats,
        connect_caveats(session, in_scope, found, local, info.net, info.has_parasitics));
    set_incomplete(session, in_scope, found, info);

    PinNotes notes;
    if (!connections(session, in_scope, found, view, page, notes, info.connections, error)) {
        return NetLookup::Failed;
    }
    notes.unbound.add_to(info.caveats);
    notes.mismatch.add_to(info.caveats);
    return NetLookup::Found;
}

// Reads `asked` as `instance.net` below the scope, at each `.` from the
// last. `local`: the net as its instance names it. With no net found,
// `error` is that of the first reading, the useful one for a dotted name.
bool below_scope(NetQuestion& question, string_view scope_path, string_view asked, NetView view,
                 const Page& page, NetAnswer& answer, string& local, QueryError& error) {
    const string_view scope = trim(scope_path);
    const string above = scope.empty() || scope == "." ? string() : string(scope) + ".";
    bool has_first = false;
    QueryError first;
    for (std::size_t dot = asked.rfind('.'); dot != string_view::npos;
         dot = dot == 0 ? string_view::npos : asked.rfind('.', dot - 1)) {
        const string_view instance = trim(asked.substr(0, dot));
        const string_view net = trim(asked.substr(dot + 1));
        if (instance.empty() || net.empty()) continue;
        QueryError reading;
        const string path = above + string(instance);
        if (net_at(question, path, net, view, page, answer, reading) == NetLookup::Found) {
            local = answer.chain.flat_prefix + string(net);
            return true;
        }
        if (!has_first) first = std::move(reading);
        has_first = true;
    }
    if (has_first) error = std::move(first);
    return false;
}

// Whether a name with a `.` can be a net of `at`: a port, a node of a line,
// or a node that `.connect` or a DSPF names
bool may_name(NetQuestion& question, const NetInstance& at, string_view name) {
    const PathLevel& level = at.path.back();
    if (!question.session().dotted_nodes(*level.level).has(name) &&
        connects_of(level).empty() &&
        question.included(at.def).empty()) {
        if (at.def == nullptr) return false;
        for (string_view port : port_names(at.def)) {
            if (equals_ignore_case(port, name)) return true;
        }
        return false;
    }
    return true;
}

// In the logical view, as written
bool has_net(NetQuestion& question, string_view scope_path, string_view net) {
    NetChain chain;
    FoundNet found;
    QueryError error;
    const string_view asked = trim(net);
    if (asked.empty() || !net_chain(question, scope_path, chain, error)) return false;
    if (asked.find('.') != string_view::npos && chain.flat_prefix.empty() &&
        !may_name(question, chain.end(), asked)) {
        return false;
    }
    const InstanceView view(question, chain.end());
    return find_net(question, view, chain.flat_prefix + string(asked), NetView::Logical, false,
                    found, error);
}

// A caveat for each other net with the same full name (`x1.n`: the net `n`
// of `x1`, and a top-level net written `x1.n`), which HSPICE joins
std::vector<string> full_name_collisions(NetQuestion& question, const NetInfo& info,
                                         string_view local_as_asked) {
    std::vector<string> caveats;
    if (info.is_ground || info.is_global) return caveats;
    const string local = ascii_lower(local_as_asked);
    const string full = info.scope.empty() ? local : info.scope + "." + local;
    auto read_as = [&](string_view instance, string_view net) {
        if (net.empty() || (instance == info.scope && net == local)) return;
        if (!has_net(question, instance, net)) return;
        const string at = instance.empty() ? "at the top level" : "of instance " + ticked(instance);
        caveats.push_back(ticked(full) + " is also the full name of net " + ticked(net) + " " +
                          at +
                          ": HSPICE joins the nets that have one full name into one node "
                          "(golden `node_dotted_collision`, `node_dotted_two_splits_a`), so "
                          "its pins are on this net too. This answer lists the pins of one of "
                          "them: net_info(\"" +
                          string(instance) + "\", \"" + string(net) + "\") lists the others");
    };
    if (full.find('.') == string::npos) return caveats;
    read_as("", full);
    for (std::size_t dot = full.find('.'); dot != string::npos; dot = full.find('.', dot + 1)) {
        read_as(string_view(full).substr(0, dot), string_view(full).substr(dot + 1));
    }
    return caveats;
}

} // namespace

bool net_by_full_name(NetQuestion& question, string_view scope_path, string_view net,
                      NetView view, const Page& page, NetAnswer& answer, QueryError& error) {
    const string_view asked = trim(net);
    string local;
    switch (net_at(question, scope_path, asked, view, page, answer, error)) {
    case NetLookup::Found: local = answer.chain.flat_prefix + string(asked); break;
    case NetLookup::Failed: return false;
    case NetLookup::NoSuchNet:
        if (!below_scope(question, scope_path, asked, view, page, answer, local, error)) {
            return false;
        }
        answer.notes.push_back(ticked(asked) + " is read as an HSPICE full node name: net " +
                               ticked(local) + " of instance " + ticked(answer.info.scope));
        break;
    }
    for (string& caveat : full_name_collisions(question, answer.info, local)) {
        answer.notes.push_back(std::move(caveat));
    }
    std::vector<string>& caveats = answer.info.caveats;
    caveats.insert(caveats.begin(), answer.notes.begin(), answer.notes.end());
    return true;
}

bool net_info(const Session& session, string_view scope_path, string_view net, NetView view,
              const Page& page, NetInfo& answer, QueryError& error) {
    NetQuestion question(session);
    NetAnswer found;
    if (!net_by_full_name(question, scope_path, net, view, page, found, error)) return false;
    answer = std::move(found.info);
    return true;
}

} // namespace spice::query
