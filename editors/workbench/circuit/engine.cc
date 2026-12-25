// circuit-engine NETLIST < QUESTIONS
//
// The questions that the circuit view asks and `spice_query` does not answer
// yet: one level of the hierarchy by instance path, with the net of each pin.
// A prototype: it belongs into the library, next to the other queries. One
// question a line, one JSON answer a line:
//
//     children<TAB>INSTANCE_PATH      (no path: the top level)
//     cells
//     files                           (all that were read)
//
// A netlist of definitions alone (a CDL export, a cell library) has no instance
// at its top level. Its top cells, those that no other cell calls, stand there
// in place of instances, and a path starts with one: `TOPCELL.X1.X2`.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "query/element.h"
#include "query/json.h"
#include "query/session.h"
#include "query/show.h"
#include "spice/circuit_index.h"
#include "text/chars.h"

using namespace spice;
using namespace spice::query;
using std::string;
using std::string_view;

namespace {

// `/proj/work/../common/cells.sp`, as an include line makes it, by its usual name. Where `work` is
// a link to another disk, `..` is not the folder that it looks like: then the real path.
string usual_path(const string& path) {
    namespace fs = std::filesystem;
    const fs::path usual = fs::path(path).lexically_normal();
    std::error_code failed;
    if (fs::equivalent(usual, path, failed)) return usual.string();
    const fs::path real = fs::canonical(path, failed);
    return failed ? usual.string() : real.string();
}

struct Navigator {
    const Session& session;
    const Circuit& circuit;
    CircuitIndex index;
    std::vector<Count> below; // the MOSFETs in one instance of each cell
    std::vector<Count> copies;
    std::vector<std::size_t> tops; // the top cells of a netlist of definitions alone
    // What each port of each cell reaches in it: SPICE has no pin directions,
    // but a port that only reaches gates is an input, one on a channel an output
    enum Reach : unsigned { kGatePin = 1, kChannel = 2, kWell = 4, kOther = 8 };
    std::vector<std::vector<unsigned>> reach;

    explicit Navigator(const Session& s) : session(s), circuit(s.circuit()), index(circuit) {
        // A cell comes after those that it calls, so one pass has the totals
        for (const Cell& cell : circuit.cells) {
            Count n = cell.mosfets.size();
            for (const Call& call : cell.calls) n = add_counts(n, below[call.cell]);
            below.push_back(n);
            copies.push_back(cell.copies);
            reach.push_back(reach_of(cell));
        }
        if (session.root_kind() == RootKind::None) find_tops();
    }

    void find_tops() {
        std::unordered_set<const SubcktDef*> called;
        for (const Cell& cell : circuit.cells) {
            for (const Call& call : cell.calls) called.insert(circuit.cells[call.cell].def);
        }
        std::unordered_map<string, std::size_t> places; // of a name in `tops`
        for (std::size_t k = 0; k < circuit.cells.size(); ++k) {
            const SubcktDef* def = circuit.cells[k].def;
            if (def == nullptr || called.count(def) != 0) continue;
            const auto [place, is_new] = places.emplace(ascii_lower(def_name(def)), tops.size());
            if (is_new) tops.push_back(k);
            else tops[place->second] = k; // defined twice: the last one counts
        }
        // One copy of each top cell, and what is in them, from the callers down
        for (std::size_t k : tops) copies[k] = 1;
        for (std::size_t k = circuit.cells.size(); k-- > 0;) {
            for (const Call& call : circuit.cells[k].calls) {
                copies[call.cell] = add_counts(copies[call.cell], copies[k]);
            }
        }
    }

    // An instance, or a top cell
    struct Place {
        string path;
        const Cell* cell = nullptr;
        std::vector<string> nets; // the net above at each port; none of a top cell
        string top;               // the top cell that the path starts with
    };

    bool find(string_view path, Place& at) const {
        if (session.root_kind() == RootKind::None) return find_below_top(path, at);
        Instance found;
        if (!index.find_instance(path, found)) return false;
        at.path = found.path;
        at.cell = found.cell;
        for (FlatNode node : found.ports) at.nets.push_back(circuit.node_name(node));
        return true;
    }

    bool find_below_top(string_view path, Place& at) const {
        // Takes `name` off the start of the path (a name can hold a `.` itself)
        auto take = [&](string_view name) {
            const std::size_t n = name.size();
            if (path.size() < n || !equals_ignore_case(path.substr(0, n), name)) return false;
            if (path.size() > n && path[n] != '.') return false;
            path.remove_prefix(std::min(path.size(), n + 1));
            return true;
        };
        for (std::size_t k : tops) {
            at.top = def_name(circuit.cells[k].def);
            if (!take(at.top)) continue;
            at.cell = &circuit.cells[k];
            break;
        }
        if (at.cell == nullptr) return false;
        at.path = at.top;
        string inside; // the path below the top cell with its last `.`
        while (!path.empty()) {
            const std::vector<Call>& calls = at.cell->calls;
            const auto next = std::find_if(calls.begin(), calls.end(),
                                           [&](const Call& call) { return take(call.name()); });
            if (next == calls.end()) return false;
            std::vector<string> nets;
            for (NodeId node : next->nodes) nets.push_back(net_above(at, node, inside));
            at.nets = std::move(nets);
            at.cell = &circuit.cells[next->cell];
            at.path += "." + string(next->name());
            inside += string(next->name()) + ".";
        }
        return true;
    }

    // A node of the cell at `at` by its name outside, `X1.X2.n`
    string net_above(const Place& at, NodeId node, const string& inside) const {
        const std::size_t shared = circuit.shared_nodes.size();
        if (node != kNoId && node >= shared && node - shared < at.nets.size()) {
            return at.nets[node - shared];
        }
        const string name = net_name(*at.cell, node);
        return node != kNoId && node >= shared ? inside + name : name;
    }

    // (the cells that `cell` calls come before it, so theirs is known)
    std::vector<unsigned> reach_of(const Cell& cell) const {
        std::vector<unsigned> all(circuit.shared_nodes.size() + cell.ports + cell.nodes.size());
        auto add = [&](NodeId node, unsigned bits) {
            if (node < all.size()) all[node] |= bits; // (not kNoId, nor a node of an instance)
        };
        for_each_list(cell, [&](const auto& list) {
            for (const auto& d : list) {
                const bool mos = d.line->kind() == RecordKind::Mosfet;
                for (std::size_t k = 0; k < d.nodes.size(); ++k) {
                    add(d.nodes[k], !mos ? kOther : k == kGate ? kGatePin : k == kBulk ? kWell
                                                                                       : kChannel);
                }
            }
        });
        for (const Call& call : cell.calls) {
            for (std::size_t k = 0; k < call.nodes.size(); ++k) add(call.nodes[k], reach[call.cell][k]);
        }
        std::vector<unsigned> ports;
        for (NodeId node : port_nodes(cell)) ports.push_back(node < all.size() ? all[node] : 0);
        return ports;
    }

    // The nodes in `cell` at its ports. Those of a top cell are own nodes of it, by the names
    // that its lines give them, and kNoId when none does.
    std::vector<NodeId> port_nodes(const Cell& cell) const {
        const std::size_t shared = circuit.shared_nodes.size();
        std::vector<NodeId> nodes;
        for (std::size_t k = 0; k < cell.ports; ++k) nodes.push_back(static_cast<NodeId>(shared + k));
        if (cell.def == nullptr || cell.ports != 0) return nodes;
        nodes.assign(cell.def->def->ports.size(), kNoId);
        std::unordered_map<string, std::size_t> ports;
        for (std::size_t k = 0; k < nodes.size(); ++k) ports.emplace(name_key(port_name(cell, k)), k);
        auto look = [&](const auto& names, std::size_t first) {
            for (std::size_t k = 0; k < names.size(); ++k) {
                const auto port = ports.find(name_key(names[k]));
                if (port != ports.end()) nodes[port->second] = static_cast<NodeId>(first + k);
            }
        };
        look(circuit.shared_nodes, 0);
        look(cell.nodes, shared);
        return nodes;
    }

    static const char* direction(unsigned reach) {
        if (reach & kWell) return "supply";
        if (reach & kChannel) return "out";
        return reach == kGatePin ? "in" : "";
    }

    string_view port_name(const Cell& cell, std::size_t k) const {
        if (!cell.port_names.empty()) return cell.port_names[k];
        return text_of(cell.def->file->text, cell.def->def->ports[k]);
    }

    string net_name(const Cell& cell, NodeId node) const {
        const std::size_t shared = circuit.shared_nodes.size();
        if (node == kNoId) return "?";
        if (node < shared) return string(circuit.shared_nodes[node]);
        std::size_t k = node - shared;
        if (k < cell.ports) return string(port_name(cell, k));
        k -= cell.ports;
        if (k < cell.nodes.size()) return string(cell.nodes[k]);
        return "(inner)";
    }

    void where(JsonWriter& out, const SourceFile* file, std::uint32_t line) const {
        const Loc loc = session.loc(file, line);
        out.string("file", usual_path(loc.file));
        out.number("line", loc.line);
    }

    void element(JsonWriter& out, const Cell& cell, const ElementLine& line,
                 const std::vector<NodeId>& nodes, const SubcktDef* callee,
                 const std::vector<unsigned>* ways = nullptr) const {
        out.string("name", line.name());
        out.string("kind", kind_name(line.kind(), line.name()));
        out.number("line", session.loc(line.file, line.name_span().line).line);
        out.key("pins");
        out.begin_array();
        for (std::size_t k = 0; k < nodes.size(); ++k) {
            out.begin_array();
            out.string(pin_role(line, k, nodes.size(), callee));
            out.string(net_name(cell, nodes[k]));
            if (ways != nullptr) out.string(direction((*ways)[k]));
            out.end_array();
        }
        out.end_array();
    }

    string children(string_view path) const {
        if (path.empty() && session.root_kind() == RootKind::None) return top_cells();
        JsonWriter out;
        Place at;
        out.begin_object();
        if (!find(path, at)) {
            out.string("error", "no instance has this path");
            out.end_object();
            return out.take();
        }
        const Cell& cell = *at.cell;
        const auto id = static_cast<std::size_t>(&cell - circuit.cells.data());
        out.string("path", at.path);
        if (!at.top.empty()) out.string("top", at.top);
        out.string("cell", cell.def == nullptr ? "" : def_name(cell.def));
        if (cell.def != nullptr) where(out, cell.def->file, cell.def->def->name.line);
        out.number("copies", copies[id]);
        out.number("mosfets", below[id]);
        out.key("ports");
        out.begin_array();
        const std::vector<NodeId> ports = port_nodes(cell);
        for (std::size_t k = 0; k < ports.size(); ++k) {
            out.begin_array();
            // (of a top cell as its lines write it: the elements have that name)
            out.string(ports[k] == kNoId ? string(port_name(cell, k)) : net_name(cell, ports[k]));
            out.string(k < at.nets.size() ? at.nets[k] : "");
            out.string(direction(reach[id][k]));
            out.end_array();
        }
        out.end_array();
        out.key("elements");
        out.begin_array();
        for (const Call& call : cell.calls) {
            const Cell& callee = circuit.cells[call.cell];
            out.begin_object();
            element(out, cell, *call.line, call.nodes, callee.def, &reach[call.cell]);
            out.string("cell", def_name(callee.def));
            out.number("mosfets", below[call.cell]);
            out.number("inside", callee.calls.size());
            out.end_object();
        }
        for_each_list(cell, [&](const auto& list) {
            for (const auto& device : list) {
                out.begin_object();
                element(out, cell, *device.line, device.nodes, nullptr);
                if (device.model != kNoId) {
                    const spice::ModelCard& card = circuit.models[device.model];
                    out.string("model", card.name);
                    if (card.type() == ModelType::Pmos) out.string("polarity", "p");
                    if (card.type() == ModelType::Nmos) out.string("polarity", "n");
                }
                out.key("params");
                out.begin_object();
                for (const Param& p : device.params) out.real(p.name, p.value);
                out.end_object();
                out.end_object();
            }
        });
        out.end_array();
        out.end_object();
        return out.take();
    }

    // The top level of a netlist of definitions alone
    string top_cells() const {
        JsonWriter out;
        out.begin_object();
        out.string("path", "");
        out.boolean("definitions", true);
        Count mosfets = 0;
        for (std::size_t k : tops) mosfets = add_counts(mosfets, below[k]);
        out.number("copies", 1);
        out.number("mosfets", mosfets);
        out.key("ports");
        out.begin_array();
        out.end_array();
        out.key("elements");
        out.begin_array();
        for (std::size_t k : tops) {
            const Cell& cell = circuit.cells[k];
            out.begin_object();
            out.string("name", def_name(cell.def));
            out.string("kind", "instance");
            out.string("cell", def_name(cell.def));
            out.number("mosfets", below[k]);
            out.number("inside", cell.calls.size());
            out.end_object();
        }
        out.end_array();
        out.end_object();
        return out.take();
    }

    // The path of one instance of each cell: the first one, level by level, in the largest top
    // cell that has the cell
    std::vector<string> first_paths() const {
        std::vector<string> paths(circuit.cells.size());
        std::vector<bool> is_known(circuit.cells.size());
        std::vector<std::size_t> found;
        auto add = [&](std::size_t cell, string path) {
            if (is_known[cell]) return;
            is_known[cell] = true;
            paths[cell] = std::move(path);
            found.push_back(cell);
        };
        std::size_t next = 0;
        auto add_below = [&] {
            for (; next < found.size(); ++next) { // (`add` makes it longer)
                const string above = paths[found[next]].empty() ? "" : paths[found[next]] + ".";
                for (const Call& call : circuit.cells[found[next]].calls) {
                    add(call.cell, above + string(call.name()));
                }
            }
        };
        if (session.root_kind() != RootKind::None) {
            add(static_cast<std::size_t>(circuit.root().cell - circuit.cells.data()), "");
            add_below();
        }
        std::vector<std::size_t> by_size = tops;
        std::stable_sort(by_size.begin(), by_size.end(),
                         [&](std::size_t a, std::size_t b) { return below[a] > below[b]; });
        for (std::size_t k : by_size) {
            add(k, def_name(circuit.cells[k].def));
            add_below();
        }
        return paths;
    }

    string files() const {
        std::set<string> paths; // (a file of `.lib` sections is read once for each)
        for (const auto& file : session.deck().files) paths.insert(file->path);
        JsonWriter out;
        out.begin_array();
        for (const string& path : paths) out.string(usual_path(path));
        out.end_array();
        return out.take();
    }

    string cells() const {
        const std::vector<string> paths = first_paths();
        JsonWriter out;
        out.begin_array();
        for (std::size_t k = 0; k < circuit.cells.size(); ++k) {
            const Cell& cell = circuit.cells[k];
            out.begin_object();
            out.string("cell", cell.def == nullptr ? "(top level)" : def_name(cell.def));
            out.number("copies", copies[k]);
            out.number("mosfets", below[k]);
            out.string("first", paths[k]);
            out.end_object();
        }
        out.end_array();
        return out.take();
    }
};

double ms_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
        .count();
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const auto start = std::chrono::steady_clock::now();
    LoadOptions options;
    options.path = argv[1];
    LoadError error;
    const auto session = Session::load(options, error);
    if (session == nullptr) return std::cerr << error.message << "\n", 1;
    const double loaded = ms_since(start);
    session->circuit();
    const double elaborated = ms_since(start);
    const Navigator navigator(*session);
    std::fprintf(stderr, "load %.0f ms, elaborate %.0f ms, index %.0f ms; %zu cells\n", loaded,
                 elaborated - loaded, ms_since(start) - elaborated,
                 session->circuit().cells.size());
    string line;
    while (std::getline(std::cin, line)) {
        const std::size_t tab = std::min(line.find('\t'), line.size());
        const string_view query = string_view(line).substr(0, tab);
        const string_view rest =
            tab < line.size() ? string_view(line).substr(tab + 1) : string_view();
        const string answer = query == "cells"   ? navigator.cells()
                              : query == "files" ? navigator.files()
                                                 : navigator.children(rest);
        std::cout << answer << "\n" << std::flush;
    }
    return 0;
}
