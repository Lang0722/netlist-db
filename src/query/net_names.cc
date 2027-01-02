#include "query/net_names.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>

#include "text/chars.h"

namespace spice::query {

using std::size_t;
using std::string_view;

namespace {

bool starts_as_piece(string_view name) {
    return name.size() > 2 && ascii_lower(name[0]) == 'n' && name[1] == '_';
}

// The net in the name of a piece at a pin of the line: the `out` of `N_out_M1_d`; empty: the name
// is another one. The name of the line can have its letter in front (`mM1`).
string_view net_in(string_view piece, string_view line) {
    if (!starts_as_piece(piece)) return {};
    for (const size_t skipped : {size_t{0}, size_t{1}}) {
        if (line.size() <= skipped + (skipped > 0 ? 1 : 0)) continue;
        const string_view name = line.substr(skipped);
        // (`_M1_d` is the shortest end)
        for (size_t at = piece.size(); at-- > 3;) {
            if (piece.size() - at < name.size() + 3) continue;
            if (piece[at] != '_' || piece[at + 1 + name.size()] != '_') continue;
            if (same_name(piece.substr(at + 1, name.size()), name)) return piece.substr(2, at - 2);
        }
    }
    return {};
}

} // namespace

// ------------------------------------------------------------------- the DSPF

NetNames::NetNames(const Session& session) : circuit_(session.circuit()) {
    session.with_dspf([&](dspf::DspfFiles& all) {
        if (all.included().empty()) return;
        for (const Cell& cell : circuit_.cells) {
            const auto own = all.included_in(cell.def);
            files_.push_back(own.empty() ? nullptr : own.front());
        }
    });
}

std::vector<std::vector<NodeId>> NetNames::joined_nodes() const {
    std::vector<std::vector<NodeId>> joined(files_.empty() ? 0 : circuit_.cells.size());
    const size_t shared = circuit_.shared_nodes.size();
    for (size_t id = 0; id < joined.size(); ++id) {
        if (files_[id] == nullptr) continue;
        const Cell& cell = circuit_.cells[id];
        const auto nodes = static_cast<NodeId>(shared + cell.ports + cell.nodes.size());
        std::vector<NodeId>& net_of = joined[id];
        // By block: the node with its name, else its first one
        std::unordered_map<std::uint32_t, NodeId> stands;
        std::vector<std::uint32_t> block_of(nodes, kNoId);
        for (auto node = static_cast<NodeId>(shared); node < nodes; ++node) {
            const string_view name = node_name(circuit_, cell, node);
            std::uint32_t block = 0;
            if (!files_[id]->first_block_of(name, block)) continue;
            block_of[node] = block;
            const auto [known, is_new] = stands.try_emplace(block, node);
            if (!is_new && same_name(name, files_[id]->block(block).net.name)) known->second = node;
        }
        // (`.global vdd` and a block of that name: the net is the one of the whole circuit, when
        // the cell has no port that is called so)
        for (NodeId node = 0; node < shared; ++node) {
            const string_view name = circuit_.shared_nodes[node];
            std::uint32_t block = 0;
            if (!files_[id]->first_block_of(name, block)) continue;
            const auto known = stands.find(block);
            if (known == stands.end() || !same_name(name, files_[id]->block(block).net.name)) {
                continue;
            }
            bool is_port = false;
            for (size_t port = 0; port < cell.ports; ++port) {
                is_port = is_port || same_name(port_name_at(cell, port), name);
            }
            if (!is_port) known->second = node;
        }
        for (NodeId node = 0; node < nodes; ++node) {
            net_of.push_back(block_of[node] == kNoId ? node : stands[block_of[node]]);
        }
    }
    return joined;
}

// ----------------------------------------------------------------- the pieces

std::vector<NetNames::Named> NetNames::named_in(const signal::CellTables& tables, CellId id) {
    const Circuit& circuit = tables.circuit();
    const Cell& cell = circuit.cells[id];
    const auto outer = static_cast<NodeId>(tables.shared() + cell.ports);
    const size_t nodes = outer + cell.nodes.size();
    std::vector<Named> nets;
    std::vector<bool> is_named(nodes, false);
    const auto add = [&](const std::vector<NodeId>& pins, string_view line) {
        for (const NodeId node : pins) {
            if (node < outer || node >= nodes) continue;
            const NodeId stands = tables.net_of(id, node);
            if (stands < outer || is_named[stands]) continue;
            if (!starts_as_piece(node_name(circuit, cell, stands))) continue;
            const string_view piece = node_name(circuit, cell, node);
            const string_view name = net_in(piece, line);
            if (name.empty()) continue;
            is_named[stands] = true;
            nets.push_back(Named{stands, name, piece});
        }
    };
    for_each_list(cell, [&](const auto& list) {
        for (const Device& device : list) add(device.nodes, device.name());
    });
    for (const Call& call : cell.calls) add(call.nodes, call.name());
    std::sort(nets.begin(), nets.end(),
              [](const Named& a, const Named& b) { return a.node < b.node; });
    return nets;
}

NameTable NetNames::table_of(const std::vector<Named>& nets) {
    return NameTable(nets.size(), [&](size_t place) { return nets[place].name; });
}

void NetNames::read_pieces(const signal::CellTables& tables, CircuitNames& names) {
    tables_ = &tables;
    for (CellId id = 0; id < circuit_.cells.size(); ++id) {
        if (!tables.wires(id).has_pieces || (!files_.empty() && files_[id] != nullptr)) continue;
        const std::vector<Named> nets = named_in(tables, id);
        const NameTable all = table_of(nets);
        const auto name_of = [&](size_t place) { return nets[place].name; };
        std::vector<bool> is_double(nets.size(), false); // another net has the name too
        for (std::uint32_t k = 0; k < nets.size(); ++k) {
            const std::uint32_t first = all.find(nets[k].name, name_of);
            if (first != k) is_double[first] = is_double[k] = true;
            const NodeId node = names.node_in(id, nets[k].name);
            if (node != kNoId && tables.net_of(id, node) != nets[k].node) is_double[k] = true;
        }
        std::vector<Named> own;
        for (size_t k = 0; k < nets.size(); ++k) {
            if (!is_double[k]) own.push_back(nets[k]);
        }
        if (own.empty()) continue;
        if (first_piece_.net.empty()) first_piece_ = Piece{own.front().name, own.front().piece};
        FromPieces& made = pieces_[id];
        made.nets = std::move(own);
        made.names = table_of(made.nets);
    }
}

// --------------------------------------------------------------- the questions

string_view NetNames::of(CellId id, NodeId node) const {
    if (node < circuit_.shared_nodes.size()) return {};
    if (!files_.empty() && files_[id] != nullptr) {
        std::uint32_t block = 0;
        const string_view name = node_name(circuit_, circuit_.cells[id], node);
        return files_[id]->first_block_of(name, block) ? files_[id]->block(block).net.name
                                                       : string_view();
    }
    const auto found = pieces_.find(id);
    if (found == pieces_.end()) return {};
    const std::vector<Named>& nets = found->second.nets;
    node = tables_->net_of(id, node);
    const auto named = std::lower_bound(nets.begin(), nets.end(), node,
                                        [](const Named& net, NodeId n) { return net.node < n; });
    return named != nets.end() && named->node == node ? named->name : string_view();
}

NodeId NetNames::find(CellId id, string_view name) const {
    const auto found = pieces_.find(id);
    if (found == pieces_.end()) return kNoId;
    const std::vector<Named>& nets = found->second.nets;
    const std::uint32_t place =
        found->second.names.find(name, [&](size_t k) { return nets[k].name; });
    return place == NameTable::kNone ? kNoId : nets[place].node;
}

} // namespace spice::query
