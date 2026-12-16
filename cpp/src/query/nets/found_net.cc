#include "query/nets/found_net.h"

#include <algorithm>

#include "query/names.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

using std::string;

namespace {

// The net of a node in a view, with its pins and what the parasitic
// lines say of the node
struct ViewNet {
    dspf::LogicalNet net;
    NetPins pins;
    dspf::NodeFacts facts;
};

// Sets `found` to the net of the node `asked` (with the key `asked_key`)
// of the definition of `nets` in `view`, and its pins. In a definition
// with an included DSPF, a node with no pin (that no block holds, in the
// logical view) is looked for among the parasitic lines: in the logical
// view it is then on the net of the first block that holds it.
bool view_net(const Database& db, const DefNets& nets, std::string_view asked,
              std::uint32_t asked_key, NetView view, ViewNet& found, QueryError& error) {
    const bool physical = view == NetView::Physical;
    found.net = physical ? dspf::physical_net(db, nets, asked_key)
                         : dspf::logical_net(db, nets, asked_key);
    found.pins = pins_on(nets, found.net.nodes());
    const dspf::IncludedDspf* dspf = dspf::included_dspf(db, nets.def());
    const bool in_block = found.net.dspf != nullptr;
    if (dspf == nullptr || !found.pins.view().empty() || (in_block && physical)) return true;
    if (!dspf::node_facts(db, nets.def(), asked, found.facts, error)) return false;
    if (!physical && !in_block && found.facts.has_block) {
        found.net = dspf::block_net(db, nets, *dspf, found.facts.block, found.net.key);
        found.pins = pins_on(nets, found.net.nodes());
    }
    return true;
}

// Sets `pins` to the parasitic pins of `net` (the physical view of the
// node `asked` of the definition of `nets`): on the nodes of its block,
// or on the node itself, and on the nodes that `.connect` joins to them.
bool parasitic_pins_of(const Database& db, const DefNets& nets, const dspf::LogicalNet& net,
                       std::string_view asked, std::vector<dspf::ParasiticPin>& pins,
                       QueryError& error) {
    NameSet nodes;
    if (net.dspf == nullptr) {
        nodes.add(asked);
    } else if (!dspf::block_nodes(*net.dspf, net.block, nodes, error)) {
        return false;
    }
    return dspf::add_joined_nodes(db, nets, net, nodes, error) &&
           dspf::parasitic_pins(db, nets.def(), nodes, pins, error);
}

// Sets `error` to the error of the net `asked`, which the definition of
// `nets` does not have, with the close names of its nets, its ports and
// `close` (the close names of the parasitic lines). Returns false.
bool no_such_net(const Database& db, const DefNets& nets, std::string_view asked,
                 const std::vector<string>& close, QueryError& error) {
    const DefId def = nets.def();
    std::vector<SuggestedName> names;
    auto add = [&](std::string_view name) {
        if (!equals_ignore_case(name, asked)) names.push_back({name, string(name)});
    };
    for (std::uint32_t key : nets.keys()) {
        if (key != kGroundKey) add(db.name(Sym{key}));
    }
    for (Sym port : db.def(def).ports) add(db.name(port));
    for (const string& name : close) add(name);
    return not_found(error, "net in `" + def_name(db, def) + "`", asked,
                     suggest_names(asked, names));
}

} // namespace

bool FoundNet::is_a_net() const {
    return !pins.view().empty() || !parasitic.empty() || only_parasitic || is_port || is_global ||
           is_ground || net.dspf != nullptr || !connected.empty();
}

NetPins pins_on(const DefNets& nets, View<std::uint32_t> nodes) {
    if (nodes.size() == 1) return NetPins(nets.pins(nets.joined(nodes[0])));
    std::vector<std::uint32_t> keys;
    for (const std::uint32_t node : nodes) keys.push_back(nets.joined(node));
    // two nodes of a DSPF net can be in one joined net
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    std::vector<NetPin> pins;
    for (const std::uint32_t key : keys) {
        const View<NetPin> on_net = nets.pins(key);
        pins.insert(pins.end(), on_net.begin(), on_net.end());
    }
    auto in_line_order = [](NetPin a, NetPin b) {
        return a.elem != b.elem ? a.elem < b.elem : a.pin < b.pin;
    };
    std::sort(pins.begin(), pins.end(), in_line_order);
    return NetPins(std::move(pins));
}

NetPins logical_pins(const Database& db, const DefNets& nets, std::uint32_t key) {
    return pins_on(nets, dspf::logical_net(db, nets, key).nodes());
}

bool find_net(const Database& db, DefId def, std::string_view asked, NetView view,
              FoundNet& found, QueryError& error) {
    const DefNets nets(db, def);
    found = FoundNet{};
    found.asked_key = asked_key(db, asked);
    ViewNet in_view;
    if (!view_net(db, nets, asked, found.asked_key, view, in_view, error)) return false;
    found.net = std::move(in_view.net);
    found.pins = std::move(in_view.pins);
    found.spelled = std::move(in_view.facts.spelled);
    if (view == NetView::Physical && dspf::included_dspf(db, def) != nullptr &&
        !parasitic_pins_of(db, nets, found.net, asked, found.parasitic, error)) {
        return false;
    }
    const std::uint32_t key = found.net.key;
    found.is_ground = key == kGroundKey;
    found.is_global = nets.is_global(key);
    found.is_port = !dspf::ports_on_net(db, nets, view, key).empty();
    found.only_parasitic = found.pins.view().empty() && found.parasitic.empty() &&
                           (!nets.pins(found.asked_key).empty() || in_view.facts.touched);
    for (const std::uint32_t joined : found.net.connected) {
        if (const ConnectedNet* net = nets.connected(joined)) found.connected.push_back(net);
    }
    return found.is_a_net() || no_such_net(db, nets, asked, in_view.facts.close, error);
}

string shown_name(const Database& db, const FoundNet& found, DefId def, std::string_view asked) {
    if (found.net.dspf != nullptr) return found.net.dspf->blocks.nets[found.net.block].name;
    if (found.is_ground && found.asked_key == kGroundKey) return string(asked);
    if (found.net.key != found.asked_key) return string(DefNets(db, def).name(found.net.key));
    Sym spelled;
    if (db.names.find(asked, spelled)) return string(db.name(spelled));
    return found.spelled.empty() ? string(asked) : found.spelled;
}

std::vector<string> unparsed_on(const Database& db, DefId def, View<NetPin> pins) {
    const Def& d = db.def(def);
    std::vector<string> names;
    std::uint32_t last = kNoElem;
    for (const NetPin& pin : pins) {
        // the pins of one element are next to each other
        if (pin.elem == last || d.elements[pin.elem].kind != ElemKind::Other) continue;
        last = pin.elem;
        names.emplace_back(db.name(d.elements[pin.elem].name));
    }
    return names;
}

View<SkippedLine> skipped_in(const Database& db, DefId def) {
    auto before = [](const SkippedLine& line, DefId wanted) { return line.def < wanted; };
    auto after = [](DefId wanted, const SkippedLine& line) { return wanted < line.def; };
    const auto first = std::lower_bound(db.skipped.begin(), db.skipped.end(), def, before);
    const auto last = std::upper_bound(first, db.skipped.end(), def, after);
    return {db.skipped.data() + (first - db.skipped.begin()),
            db.skipped.data() + (last - db.skipped.begin())};
}

} // namespace spice::query
