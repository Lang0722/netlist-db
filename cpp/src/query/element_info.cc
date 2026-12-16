#include "query/element_info.h"

#include <algorithm>

#include "query/connect_notes.h"
#include "query/netkey.h"
#include "query/other_runs.h"
#include "query/paths/caveats.h"
#include "query/paths/walk.h"
#include "query/rcl.h"
#include "query/show.h"

namespace spice::query {

namespace {

using std::string;

void add(std::vector<string>& caveats, std::vector<string> more) {
    for (string& caveat : more) caveats.push_back(std::move(caveat));
}

// The pins of the element `e` of `holder`, in the order of its line, with
// their roles: the port names of `ports` for an X line (null: its node
// count is not the port count, or no definition is visible). A pin on a
// node that `.connect` joins to a node that HSPICE keeps names that net
// too.
std::vector<PinNet> pin_nets(const Database& db, const DefNets& nets, const Element& e,
                             const Def* ports) {
    std::vector<PinNet> pins;
    for (Sym node : db.def(nets.def()).pins_of(e)) {
        const PinRole role = pin_role(e.kind, pins.size());
        PinNet pin;
        switch (role.kind) {
        case PinRole::Kind::Fixed: pin.role = role.fixed; break;
        case PinRole::Kind::Extra: pin.role = "e" + std::to_string(role.number); break;
        case PinRole::Kind::Node: pin.role = "n" + std::to_string(role.number); break;
        case PinRole::Kind::Port:
            pin.role = ports != nullptr && role.number < ports->ports.size()
                           ? string(db.name(ports->ports[role.number]))
                           : "n" + std::to_string(role.number + 1);
            break;
        }
        pin.net = string(db.name(node));
        pin.joined_net = string(nets.moved_to(node));
        pins.push_back(std::move(pin));
    }
    return pins;
}

// The caveats of the pins `pins` of the element `e` that come from
// `.connect`, as `net_info` gives them for their nets: the pins that it
// moves to another net, then for each net of a pin (in the order of the
// pins, each once) its statements in `.if` branches and in `.alter`
// blocks.
std::vector<string> pin_connect_caveats(const Database& db, const DefNets& nets, const Element& e,
                                        const std::vector<PinNet>& pins) {
    std::vector<string> caveats;
    const Def& holder = db.def(nets.def());
    if (holder.connects.empty()) return caveats;
    // two nets can name one `.alter` statement: each caveat once
    auto add_once = [&](string caveat) {
        if (caveat.empty()) return;
        if (std::find(caveats.begin(), caveats.end(), caveat) != caveats.end()) return;
        caveats.push_back(std::move(caveat));
    };
    add_once(connect_pins_caveat(db, e, pins));
    std::vector<std::uint32_t> seen;
    for (Sym node : holder.pins_of(e)) {
        const std::uint32_t key = nets.key(node);
        if (std::find(seen.begin(), seen.end(), key) != seen.end()) continue;
        seen.push_back(key);
        if (const ConnectedNet* joined = nets.connected(key)) {
            add_once(connect_if_caveat(db, nets.def(), *joined));
        }
        for (string& caveat : connect_alter_caveats(db, nets, key, net_key(db, node))) {
            add_once(std::move(caveat));
        }
    }
    return caveats;
}

// The caveats of the element `e` at the end of the walked path `walked`:
// a type with no reader, an X line with no visible definition, or one
// whose node count is not the port count (`port_names`: it is; `e` has
// `pins` nodes).
std::vector<string> element_caveats(const Database& db, const Walk& walked, const Element& e,
                                    std::size_t pins, bool port_names) {
    std::vector<string> caveats;
    if (e.kind == ElemKind::Other) {
        caveats.push_back("element type not parsed: its node list and its parameters are not "
                          "trusted");
    }
    const DefId binding = walked.binding();
    if (e.kind == ElemKind::Instance && binding == kNoDef && e.callee != kNoSym) {
        caveats.push_back("no definition of subckt " + ticked(db.name(e.callee)) +
                          " is visible on this path (diagnostic `unresolved_subckt`); its pins "
                          "are listed as n1, n2, …");
    } else if (binding != kNoDef && !port_names) {
        caveats.push_back(ticked(db.name(e.name)) + " has " + std::to_string(pins) +
                          " nodes, but subckt `" + def_name(db, binding) + "` has " +
                          std::to_string(db.def(binding).ports.size()) +
                          " ports: HSPICE rejects the deck (diagnostic `port_count_mismatch`); "
                          "its pins are listed as n1, n2, …");
    }
    return caveats;
}

// Sets the model and the parameters of `answer` as the line `at` writes
// them: for an R, C or L line, as HSPICE reads the words after the nodes.
// Returns why such a line has no value, or why HSPICE rejects it.
std::vector<string> set_written(const Database& db, ElemAt at, ElementInfo& answer) {
    const Def& holder = db.def(at.holder);
    const Element& e = holder.elements[at.elem];
    std::vector<string> why;
    Sym model = e.model;
    if (is_rcl(e.kind)) {
        const RclReading reading = read_rcl(db, at.holder, at.elem);
        model = reading.model;
        answer.params = shown_params(db, reading, why);
    } else {
        for (const ParamDef& p : holder.params_of(e)) answer.params.push_back(name_text(db, p));
    }
    if (model != kNoSym) answer.model = string(db.name(model));
    return why;
}

} // namespace

bool element_info(const Database& db, std::string_view path, ElementInfo& answer,
                  QueryError& error) {
    Walk walked;
    if (!walk(db, path, Want::Element, walked, error)) return false;
    const ElemAt at = walked.element();
    if (!at.is_set()) {
        return bad_argument(error, "the path is empty: it names the root, not an element");
    }
    const Def& holder = db.def(at.holder);
    const Element& e = holder.elements[at.elem];
    const std::size_t pin_count = holder.pins_of(e).size();
    // port names only when the node count is the port count, as in
    // `net_info`: else `n1`, `n2`, ...
    const DefId binding = walked.binding();
    const Def* ports = binding != kNoDef ? &db.def(binding) : nullptr;
    if (ports != nullptr && ports->ports.size() != pin_count) ports = nullptr;
    const DefNets nets(db, at.holder);

    answer = ElementInfo{};
    answer.path = walked.path;
    answer.kind = string(kind_name(e.kind, e.letter));
    answer.def = def_name(db, at.holder);
    answer.pins = pin_nets(db, nets, e, ports);
    if (e.callee != kNoSym) answer.callee = string(db.name(e.callee));
    if (binding != kNoDef) answer.binds_to = def_name(db, binding);
    answer.loc = loc_of(db, e.loc);

    answer.caveats = walked.caveats;
    add(answer.caveats, element_caveats(db, walked, e, pin_count, ports != nullptr));
    add(answer.caveats, path_caveats(db, walked));
    add(answer.caveats, path_alter_caveats(db, walked));
    add(answer.caveats, set_written(db, at, answer));
    add(answer.caveats, pin_connect_caveats(db, nets, e, answer.pins));
    return true;
}

} // namespace spice::query
