// What is on a net: in the level where it is seen, above it, and in the blocks that it goes into.
// And which nets some elements of a level share, or have with the rest of it.
#include <algorithm>
#include <map>
#include <unordered_set>

#include "spice/netlist.h"
#include "text/chars.h"
#include "view/navigator.h"
#include "view/parameters.h"
#include "view/results.h"

namespace spice::view {

using std::size_t;
using std::string;
using std::string_view;

namespace {

bool is_any(const Ends& ends) {
    return std::any_of(ends.begin(), ends.end(), [](Count n) { return n != 0; });
}

} // namespace

// The nets of all levels of a CDL file stand in a comment, `*.GLOBAL VDD! VSS!`, in its first
// lines. (HSPICE knows only `.global`: in a netlist with instances the comment is none of ours.)
void Navigator::read_global_comments() {
    std::unordered_set<string> known;
    for (string_view name : circuit_.shared_nodes) known.insert(name_key(name));
    for (const auto& file : session_.deck().files) {
        string_view text = string_view(file->text).substr(0, 65536);
        while (!text.empty()) {
            string_view line = text.substr(0, text.find('\n'));
            text.remove_prefix(std::min(text.size(), line.size() + 1));
            if (!starts_with_ignore_case(line, "*.global")) continue;
            line.remove_prefix(8);
            while (!line.empty()) {
                const size_t start = line.find_first_not_of(" \t\r");
                if (start == string_view::npos) break;
                const size_t end = std::min(line.find_first_of(" \t\r", start), line.size());
                string_view name = line.substr(start, end - start);
                line.remove_prefix(end);
                if (name.size() > 2 && name[name.size() - 2] == ':') {
                    name.remove_suffix(2); // `VDD:P`
                }
                if (known.insert(name_key(name)).second) comment_globals_.emplace_back(name);
            }
        }
    }
}

size_t Navigator::global_of(const Cell& cell, NodeId node) const {
    const size_t shared = circuit_.shared_nodes.size();
    if (node < shared) return node;
    const size_t k = node - shared - cell.ports;
    if (comment_globals_.empty() || node - shared < cell.ports || k >= cell.nodes.size()) {
        return kNoGlobal;
    }
    for (size_t g = 0; g < comment_globals_.size(); ++g) {
        if (same_name(cell.nodes[k], comment_globals_[g])) return shared + g;
    }
    return kNoGlobal;
}

NodeId Navigator::node_of_global(CellId id, size_t global) {
    const size_t shared = circuit_.shared_nodes.size();
    if (global < shared) return static_cast<NodeId>(global);
    const NodeId node = names_.node_in(id, comment_globals_[global - shared]);
    return node != kNoId && node - shared >= circuit_.cells[id].ports ? node : kNoId;
}

size_t Navigator::global_named(string_view name) {
    const NodeId node = names_.shared_node(is_ground_name(name) ? "0" : name);
    if (node != kNoId) return node;
    for (size_t g = 0; g < comment_globals_.size(); ++g) {
        if (same_name(name, comment_globals_[g])) return circuit_.shared_nodes.size() + g;
    }
    return kNoGlobal;
}

bool Navigator::find_global(CellId start, size_t global, Net& net) {
    if (ends_.empty()) make_ends();
    const auto has = [&](CellId id) { return ends_[id].globals.count(global) != 0; };
    net = Net();
    for (CellId id = start; has(id);) {
        net.node = node_of_global(id, global);
        if (net.node != kNoId) return true;
        const std::vector<Call>& calls = circuit_.cells[id].calls;
        const auto call = std::find_if(calls.begin(), calls.end(), [&](const Call& one) {
            return devices_.kind_of(one).empty() && has(one.cell);
        });
        if (call == calls.end()) return false;
        net.way.push_back(&*call);
        id = call->cell;
    }
    return false;
}

// (the cells that a cell calls come before it)
void Navigator::make_ends() {
    const size_t shared = circuit_.shared_nodes.size();
    ends_.reserve(circuit_.cells.size());
    for (const Cell& cell : circuit_.cells) {
        CellEnds mine;
        std::vector<Ends> near(shared + cell.ports);
        std::vector<size_t> global(comment_globals_.empty() ? 0 : cell.nodes.size(), kNoGlobal);
        for (size_t k = 0; k < global.size(); ++k) {
            global[k] = global_of(cell, static_cast<NodeId>(shared + cell.ports + k));
        }
        const auto add = [&](NodeId node, const Ends& more) {
            if (node < near.size()) return plus(near[node], more);
            const size_t k = node - near.size();
            if (k < global.size() && global[k] != kNoGlobal && is_any(more)) {
                plus(mine.globals[global[k]], more);
            }
        };
        devices_.for_each_part(
            cell, [&](const ElementLine&, const std::vector<NodeId>& nodes, string_view kind) {
                if (kind.empty()) return;
                for (size_t k = 0; k < nodes.size(); ++k) {
                    Ends one{};
                    one[end_of(kind, k)] = 1;
                    add(nodes[k], one);
                }
            });
        for (const Call& call : cell.calls) {
            if (!devices_.kind_of(call).empty()) continue;
            const CellEnds& inner = ends_[call.cell];
            for (size_t k = 0; k < call.nodes.size(); ++k) add(call.nodes[k], inner.ports[k]);
            for (const auto& [id, ends] : inner.globals) plus(mine.globals[id], ends);
        }
        for (size_t id = 0; id < shared; ++id) {
            if (is_any(near[id])) plus(mine.globals[id], near[id]);
        }
        mine.ports.assign(near.begin() + static_cast<std::ptrdiff_t>(shared), near.end());
        if (is_extracted(cell)) mine.is_unread.assign(cell.ports, true);
        for (const Call& call : cell.calls) {
            const std::vector<bool>& inner = ends_[call.cell].is_unread;
            for (size_t k = 0; k < inner.size(); ++k) {
                if (!inner[k] || call.nodes[k] < shared || call.nodes[k] - shared >= cell.ports) {
                    continue;
                }
                mine.is_unread.resize(cell.ports);
                mine.is_unread[call.nodes[k] - shared] = true;
            }
        }
        ends_.push_back(std::move(mine));
    }
}

bool Navigator::is_extracted(const Cell& cell) const {
    const auto& files = session_.line_maps();
    if (files.empty()) return false;
    bool is = cell.def != nullptr && files.count(cell.def->file) != 0;
    if (!is) {
        devices_.for_each_part(cell, [&](const ElementLine& line, const std::vector<NodeId>&,
                                         string_view) { is = is || files.count(line.file) != 0; });
    }
    return is;
}

bool Navigator::find_net(const Place& at, string_view name, Net& net) {
    const CellId id = id_of(*at.cell);
    if (is_ground_name(name)) name = "0"; // (so a port `gnd` is found too: its name is that)
    Way way = at.way, more;
    NodeId node = names_.node_in(id, name);
    if (node == kNoId && !names_.find_node(id, name, more, node)) return false;
    way.insert(way.end(), more.begin(), more.end());
    net = home_of(at.start, std::move(way), node);
    return true;
}

// The pins on a net, those of one kind after those of another: from the instance where the net is
// at home down into each block that has one.
class NetWalk {
  public:
    NetWalk(Navigator& in, size_t global) : in_(in), global_(global) {}

    using Row = Navigator::PinRow;

    // At most `most` pins of the kind `end` on `nodes` in the cell `id` and below
    void add(CellId id, const string& path, const std::vector<NodeId>& nodes, End end, size_t most,
             std::vector<Row>& rows) {
        const Cell& cell = in_.circuit_.cells[id];
        const std::vector<Pin>& pins = pins_on(id, nodes);
        const size_t devices = device_count(cell);
        std::map<size_t, std::vector<NodeId>> below; // the calls to go into, with the nodes there
        const size_t shared = in_.circuit_.shared_nodes.size();
        for (const Pin& pin : pins) {
            if (rows.size() >= most) return;
            const bool is_call = pin.part >= devices;
            const Call* call = is_call ? &cell.calls[pin.part - devices] : nullptr;
            const Device* device = is_call ? nullptr : &device_at(cell, pin.part);
            const string_view kind =
                is_call ? in_.devices_.kind_of(*call) : in_.devices_.kind_of(*device);
            if (!kind.empty()) {
                if (end_of(kind, pin.place) != end) continue;
                const std::vector<NodeId>& all = is_call ? call->nodes : device->nodes;
                rows.push_back(Row{path, &cell, is_call ? call->line : device->line,
                                   is_call ? in_.circuit_.cells[call->cell].def : nullptr, kind,
                                   pin.place, all.size(), all[pin.place]});
            } else if (in_.ends_[call->cell].ports[pin.place][end] != 0) {
                below[pin.part - devices].push_back(static_cast<NodeId>(shared + pin.place));
            }
        }
        if (global_ != Navigator::kNoGlobal) {
            for (size_t k = 0; k < cell.calls.size(); ++k) {
                if (!in_.devices_.kind_of(cell.calls[k]).empty()) continue;
                const auto& globals = in_.ends_[cell.calls[k].cell].globals;
                const auto one = globals.find(global_);
                if (one == globals.end() || one->second[end] == 0) continue;
                const NodeId node = in_.node_of_global(cell.calls[k].cell, global_);
                std::vector<NodeId>& nodes_there =
                    below[k]; // (also without a node: a cell below it can have it)
                if (node != kNoId) nodes_there.push_back(node);
            }
        }
        for (const auto& [k, nodes_there] : below) {
            if (rows.size() >= most) return;
            const Call& call = cell.calls[k];
            add(call.cell, path + (path.empty() ? "" : ".") + string(call.name()), nodes_there, end,
                most, rows);
        }
    }

    // All pins on `nodes` in the cell `id` and below, but for a net of all levels only those near
    Ends count(CellId id, const std::vector<NodeId>& nodes) {
        const Cell& cell = in_.circuit_.cells[id];
        const size_t devices = device_count(cell);
        Ends sum{};
        for (const Pin& pin : pins_on(id, nodes)) {
            const bool is_call = pin.part >= devices;
            const string_view kind = is_call ? in_.devices_.kind_of(cell.calls[pin.part - devices])
                                             : in_.devices_.kind_of(device_at(cell, pin.part));
            if (!kind.empty()) {
                sum[end_of(kind, pin.place)] = add_counts(sum[end_of(kind, pin.place)], 1);
            } else {
                plus(sum, in_.ends_[cell.calls[pin.part - devices].cell].ports[pin.place]);
            }
        }
        return sum;
    }

  private:
    struct Pin {
        std::uint32_t part = 0; // the number of the device, or of the call after all devices
        std::uint32_t place = 0;
    };

    // (a cell is read once for each set of nodes, however many instances it has)
    const std::vector<Pin>& pins_on(CellId id, const std::vector<NodeId>& nodes) {
        const auto known = pins_.emplace(std::make_pair(id, nodes), std::vector<Pin>());
        std::vector<Pin>& pins = known.first->second;
        if (!known.second) return pins;
        const Cell& cell = in_.circuit_.cells[id];
        std::uint32_t part = 0;
        const auto look = [&](const std::vector<NodeId>& there) {
            for (std::uint32_t k = 0; k < there.size(); ++k) {
                if (std::find(nodes.begin(), nodes.end(), there[k]) != nodes.end()) {
                    pins.push_back(Pin{part, k});
                }
            }
            ++part;
        };
        for_each_list(cell, [&](const auto& list) {
            for (const Device& device : list) look(device.nodes);
        });
        for (const Call& call : cell.calls) look(call.nodes);
        return pins;
    }

    Navigator& in_;
    const size_t global_;
    std::map<std::pair<CellId, std::vector<NodeId>>, std::vector<Pin>> pins_;
};

string Navigator::net(string_view path, string_view name, size_t most) {
    Place at;
    Net net;
    if (!find_place(path, at)) return error_text("no instance has this path");
    if (!find_net(at, name, net) || net.node == kNoId) {
        return error_text("this level has no such net");
    }
    if (ends_.empty()) make_ends();

    const Cell& home = cell_at(at.start, net.way);
    const size_t shared = circuit_.shared_nodes.size(), global = global_of(home, net.node);
    const auto path_of = [&](size_t depth) {
        string text = at.top;
        for (size_t k = 0; k < depth; ++k) {
            text += (text.empty() ? "" : ".") + string(net.way[k]->name());
        }
        return text;
    };
    // Where to look: from the home of the net down, or from the start for a net of all levels. And
    // in each level above, where a line can name it too (`V1 Xb.vreg 0 1`).
    struct Start {
        CellId cell;
        string path;
        std::vector<NodeId> nodes;
    };
    std::vector<Start> starts;
    if (global != kNoGlobal) {
        const NodeId node = node_of_global(at.start, global);
        starts.push_back({at.start, path_of(0),
                          node == kNoId ? std::vector<NodeId>() : std::vector<NodeId>{node}});
    } else {
        starts.push_back({id_of(home), path_of(net.way.size()), {net.node}});
        FlatNode place = net.node - shared - home.ports;
        for (size_t depth = net.way.size(); depth-- > 0;) {
            place += net.way[depth]->first_node;
            const Way way(net.way.begin(), net.way.begin() + static_cast<std::ptrdiff_t>(depth));
            const Cell& cell = cell_at(at.start, way);
            const auto inner =
                std::lower_bound(cell.inner_nodes.begin(), cell.inner_nodes.end(), place);
            if (inner == cell.inner_nodes.end() || *inner != place) continue;
            const size_t k = static_cast<size_t>(inner - cell.inner_nodes.begin());
            starts.push_back({id_of(cell),
                              path_of(depth),
                              {static_cast<NodeId>(shared + cell.ports + cell.nodes.size() + k)}});
        }
    }

    NetWalk walk(*this, global);
    Ends counts{};
    if (global != kNoGlobal) {
        const auto& all = ends_[at.start].globals;
        if (const auto one = all.find(global); one != all.end()) counts = one->second;
    } else {
        for (const Start& start : starts) plus(counts, walk.count(start.cell, start.nodes));
    }

    const std::vector<NodeId> ports = net.way.empty() ? port_nodes(home) : std::vector<NodeId>();
    const bool is_pin =
        std::find(ports.begin(), ports.end(), net.node) != ports.end(); // (of a top cell)
    JsonWriter out;
    out.begin_object();
    out.string("net", name);
    out.string("path", at.path);
    out.string("whole", full_name(at.start, net));
    out.string("name", net_name(home, net.node));
    out.string("home", path_of(global != kNoGlobal ? 0 : net.way.size()));
    out.string("kind", net.node == kGround   ? "ground"
                       : global != kNoGlobal ? "global"
                       : is_pin              ? "pin"
                                             : "net");
    if (results_ != nullptr) {
        const double volts =
            results_->volts(results_->number_of({"", at.top, at.start, net.way, &home}), net.node);
        if (!std::isnan(volts)) out.real("volts", volts);
    }
    PinRows rows;
    for (size_t k = 0; k < kEnds; ++k) {
        if (counts[k] == 0) continue;
        for (const Start& start : starts) {
            walk.add(start.cell, start.path, start.nodes, static_cast<End>(k), most, rows[k]);
        }
    }
    write_ends(out, counts, rows);
    out.end_object();
    return out.take();
}

void Navigator::write_ends(JsonWriter& out, const Ends& counts, const PinRows& rows) const {
    static constexpr const char* kNames[] = {"drives", "gates", "passives", "bulks", "unknowns"};
    out.key("counts");
    out.begin_object();
    for (size_t k = 0; k < kEnds; ++k) out.number(kNames[k], counts[k]);
    out.end_object();
    out.key("ends");
    out.begin_object();
    for (size_t k = 0; k < kEnds; ++k) {
        out.key(kNames[k]);
        out.begin_array();
        for (const PinRow& row : rows[k]) {
            out.begin_object();
            out.string("path", row.path);
            out.string("cell", name_of(*row.cell));
            out.string("name", row.line->name());
            out.string("kind", row.kind);
            out.string("pin",
                       Navigator::pin_name(*row.line, row.kind, row.pin, row.pins, row.callee));
            out.number("place", row.pin);
            out.string("net", net_name(*row.cell, row.node));
            out.end_object();
        }
        out.end_array();
    }
    out.end_object();
}

// (a level can have millions of elements: it is read as often for a thousand names as for one)
string Navigator::around(string_view path, size_t most, const std::vector<string>& names) {
    Place at;
    if (!find_place(path, at)) return error_text("no instance has this path");
    const Cell& cell = *at.cell;
    const auto middle = std::find(names.begin(), names.end(), string());
    std::unordered_map<string, bool> wanted; // is it there?
    for (auto name = names.begin(); name != middle; ++name) wanted.emplace(name_key(*name), false);

    struct Wire {
        NodeId node;
        string_view asked;
        size_t mine, others;
        std::vector<string_view> names;
        const ElementLine* last;
    };
    std::vector<Wire> nets;
    std::vector<std::uint32_t> places(all_nodes(cell).size(), kNoId); // of each node in `nets`
    const auto add = [&](NodeId node, string_view asked) {
        if (node >= places.size() || places[node] != kNoId) return;
        places[node] = static_cast<std::uint32_t>(nets.size());
        nets.push_back(Wire{node, asked, 0, 0, {}, nullptr});
    };
    std::vector<string> missing, missing_nets;
    for (auto name = middle; name != names.end(); ++name) {
        if (name->empty()) continue;
        const string_view own = is_ground_name(*name) ? string_view("0") : string_view(*name);
        NodeId node = names_.node_in(id_of(cell), own);
        if (node == kNoId) node = names_.shared_node(own);
        if (node != kNoId) {
            add(node, *name);
        } else {
            missing_nets.push_back(*name);
        }
    }
    Lines chosen;
    string key;
    devices_.for_each_part(
        cell, [&](const ElementLine& line, const std::vector<NodeId>& nodes, string_view) {
            name_key(line.name(), key);
            const auto one = wanted.find(key);
            if (one == wanted.end() || one->second) return;
            one->second = true;
            chosen.insert(&line);
            for (NodeId node : nodes) add(node, "");
        });
    devices_.for_each_part(
        cell, [&](const ElementLine& line, const std::vector<NodeId>& nodes, string_view) {
            const bool is_mine = chosen.count(&line) != 0;
            for (NodeId node : nodes) {
                if (node >= places.size() || places[node] == kNoId) continue;
                Wire& net = nets[places[node]];
                if (net.last == &line) continue; // (another pin of it is on this net)
                net.last = &line;
                ++(is_mine ? net.mine : net.others);
                if (!is_mine && net.names.size() < most) net.names.push_back(line.name());
            }
        });
    // (a net of all levels is in those where something is on it)
    const auto is_elsewhere = [&](const Wire& net) {
        return net.node < circuit_.shared_nodes.size() && net.mine + net.others == 0;
    };
    for (const Wire& net : nets) {
        if (is_elsewhere(net)) missing_nets.emplace_back(net.asked);
    }
    nets.erase(std::remove_if(nets.begin(), nets.end(), is_elsewhere), nets.end());
    for (auto name = names.begin(); name != middle; ++name) {
        if (!wanted[name_key(*name)]) missing.push_back(*name);
    }
    missing.insert(missing.end(), missing_nets.begin(), missing_nets.end());

    const std::uint32_t number = results_ == nullptr ? Results::kNone : results_->number_of(at);
    const std::vector<unsigned> reach = reach_in(cell, &chosen);
    JsonWriter out;
    out.begin_object();
    out.string("path", at.path);
    out.key("elements");
    out.begin_array();
    Parameters parameters(session_, circuit_, at);
    write_elements(out, cell, parameters, number, true,
                   [&](const ElementLine& line, string_view) { return chosen.count(&line) != 0; });
    out.end_array();
    out.key("missing");
    out.begin_array();
    for (const string& name : missing) out.string(name);
    out.end_array();
    out.key("nets");
    out.begin_array();
    for (const Wire& net : nets) {
        out.begin_object();
        out.string("net", net_name(cell, net.node));
        out.string("way", direction(net.node < reach.size() ? reach[net.node] : 0));
        out.number("mine", net.mine);
        out.number("others", net.others);
        out.key("names");
        out.begin_array();
        for (string_view name : net.names) out.string(name);
        out.end_array();
        out.end_object();
    }
    out.end_array();
    if (number != Results::kNone) {
        std::vector<NodeId> nodes;
        for (const Wire& net : nets) nodes.push_back(net.node);
        out.key("volts");
        write_volts(out, cell, number, nodes);
    }
    out.end_object();
    return out.take();
}

} // namespace spice::view
