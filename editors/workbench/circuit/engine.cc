// circuit-engine NETLIST < QUESTIONS
//
// The questions that the circuit view asks and `spice_query` does not answer
// yet: one level of the hierarchy by instance path, with the net of each pin.
// A prototype: it belongs into the library, next to the other queries. One
// question a line, one JSON answer a line:
//
//     children<TAB>INSTANCE_PATH      (no path: the top level)
//     cells
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "query/element.h"
#include "query/json.h"
#include "query/session.h"
#include "query/show.h"
#include "spice/circuit_index.h"

using namespace spice;
using namespace spice::query;
using std::string;
using std::string_view;

namespace {

struct Navigator {
    const Session& session;
    const Circuit& circuit;
    CircuitIndex index;
    std::vector<Count> below; // the MOSFETs in one instance of each cell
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
            reach.push_back(reach_of(cell));
        }
    }

    // (the cells that `cell` calls come before it, so theirs is known)
    std::vector<unsigned> reach_of(const Cell& cell) const {
        std::vector<unsigned> ports(cell.ports, 0);
        const std::size_t shared = circuit.shared_nodes.size();
        auto add = [&](NodeId node, unsigned bits) {
            if (node != kNoId && node >= shared && node - shared < cell.ports)
                ports[node - shared] |= bits;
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
        return ports;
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
        out.string("file", loc.file);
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
        JsonWriter out;
        Instance at;
        out.begin_object();
        if (!index.find_instance(path, at)) {
            out.string("error", "no instance has this path");
            out.end_object();
            return out.take();
        }
        const Cell& cell = *at.cell;
        const auto id = static_cast<std::size_t>(&cell - circuit.cells.data());
        out.string("path", at.path);
        out.string("cell", cell.def == nullptr ? "" : def_name(cell.def));
        if (cell.def != nullptr) where(out, cell.def->file, cell.def->def->name.line);
        out.number("copies", cell.copies);
        out.number("mosfets", below[id]);
        out.key("ports");
        out.begin_array();
        for (std::size_t k = 0; k < cell.ports; ++k) {
            out.begin_array();
            out.string(port_name(cell, k));
            out.string(k < at.ports.size() ? circuit.node_name(at.ports[k]) : "");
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

    string cells() const {
        JsonWriter out;
        out.begin_array();
        for (std::size_t k = 0; k < circuit.cells.size(); ++k) {
            const Cell& cell = circuit.cells[k];
            out.begin_object();
            out.string("cell", cell.def == nullptr ? "(top level)" : def_name(cell.def));
            out.number("copies", cell.copies);
            out.number("mosfets", below[k]);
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
        const string answer = query == "cells" ? navigator.cells() : navigator.children(rest);
        std::cout << answer << "\n" << std::flush;
    }
    return 0;
}
